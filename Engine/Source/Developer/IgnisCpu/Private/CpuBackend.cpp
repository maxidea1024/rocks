#include "CpuBackend.h"

#include <Base/NumericLimits.h>
#include <IgnisCore/Estimate/BakeOpenPoints.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <IgnisCore/Sky/TraceBakeSky.h>
#include <IgnisCore/Volume/BakeVolumeSampler.h>
#include <IgnisCpu/CpuBackendVersion.h>
#include <IgnisCpu/MakeCpuBackend.h>

namespace rocks::ignis {

namespace CpuBackend_cpp {

// 표본 수가 아주 많으면 texel 하나가 오래 걸린다. 멈춘 것으로 보이지 않게 이만큼마다 일을 센다.
constexpr uint32 SamplesPerWork = 1024;

void CountWork(const CpuBackendOptions& options) noexcept {
    if (options.workCounter != nullptr) {
        (void)options.workCounter->FetchAdd<platform::MemoryOrder::Relaxed>(1);
    }
}

// texel 하나의 반구 하나에 표본을 더한다.
struct TexelJob {
    const BakePathEstimator& estimator;
    const CpuBackendOptions& options;
    Span<const BakeTexelPoint> points;
    BakeOpenPoints open;
    uint32 component = 0;
    uint32 lod = 0;
    uint32 firstSample = 0;
    uint32 sampleCount = 0;

    // 돌려주는 값은 반투명 층이 넘친 광선 수다.
    uint64 Run(uint32 seed, bool isFlipped, BakeTexelAccumulator& accumulator) const noexcept {
        uint64 overflowRays = 0;
        for (uint32 offset = 0; offset < sampleCount; ++offset) {
            const uint32 sample = firstSample + offset;
            const BakePathStart front =
                BakePathStartOf(points[open.IndexOf(sample)], component, lod);
            const BakePathSample path = estimator.Estimate(
                isFlipped ? FlippedBakePathStart(front) : front, BakeSequence(seed, sample));
            accumulator.Add(path);
            overflowRays += path.overflowRays;
            if ((offset + 1) % SamplesPerWork == 0) {
                CountWork(options);
            }
        }

        return overflowRays;
    }
};

// 줄 구간의 texel이 모두 firstSample개까지 끝났는지다.
bool AreRowsAt(const BakeUnitData& data, BakeRowRange rows, uint32 firstSample) noexcept {
    const uint32 width = data.unit.rect.width;
    for (uint32 texel = rows.begin * width; texel < rows.end * width; ++texel) {
        for (uint32 hemisphere = 0;
             hemisphere < data.hemispheres && !data.points.PointsOf(texel).IsEmpty();
             ++hemisphere) {
            if (data.At(texel, hemisphere).FinishedSamples() != firstSample) {
                return false;
            }
        }
    }

    return true;
}

// 점이 모두 firstSample개까지 끝났는지다.
bool ArePointsAt(Span<const BakeVolumeAccumulator> accumulators, uint32 firstSample) noexcept {
    for (const BakeVolumeAccumulator& accumulator : accumulators) {
        for (const BakeVolumeHemisphere& hemisphere : accumulator.hemispheres) {
            if (hemisphere.FinishedSamples() != firstSample) {
                return false;
            }
        }
    }

    return true;
}

} // namespace CpuBackend_cpp

uint32 CpuBackend::Version() const noexcept {
    return CpuBackendVersion;
}

Result<void> CpuBackend::Prepare(const BakeScene& scene, const CancelToken& cancel) noexcept {
    if (trace_.HasValue()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    ErrorCode error = ErrorCode::None;
    RunDeterministicBody([&]() noexcept { error = PrepareTables(scene, cancel); });
    if (error != ErrorCode::None) {
        // 부르는 쪽이 메모리를 비우고 다시 준비할 수 있게 한다.
        rays_.Reset();
        lighting_.Reset();
        trace_.Reset();
        return Result<void>::Failure(error);
    }

    return Result<void>::Success();
}

ErrorCode CpuBackend::PrepareTables(const BakeScene& scene, const CancelToken& cancel) noexcept {
    auto trace = BakeTraceScene::TryMake(scene, *allocator_);
    if (!trace) {
        return trace.Error();
    }

    trace_.Emplace(static_cast<BakeTraceScene&&>(trace.Value()));
    CpuBackend_cpp::CountWork(options_);
    if (cancel.IsCancellationRequested()) {
        return ErrorCode::Cancelled;
    }

    auto lighting = BakeLighting::TryMake(scene, *allocator_);
    if (!lighting) {
        return lighting.Error();
    }

    lighting_.Emplace(static_cast<BakeLighting&&>(lighting.Value()));
    CpuBackend_cpp::CountWork(options_);
    auto rays = CpuRayScene::TryMake(trace_.Value(), options_, cancel, *allocator_);
    if (!rays) {
        return rays.Error();
    }

    rays_.Emplace(static_cast<CpuRayScene&&>(rays.Value()));
    return ErrorCode::None;
}

Result<void> CpuBackend::Accumulate(BakeRowRange rows, uint32 firstSample, uint32 sampleCount,
                                    BakeUnitData& data, const CancelToken& cancel) noexcept {
    if (!rays_.HasValue()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (rows.begin > rows.end || rows.end > data.unit.rect.height ||
        sampleCount > NumericLimits<uint32>::Max() - firstSample ||
        !CpuBackend_cpp::AreRowsAt(data, rows, firstSample)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ErrorCode error = ErrorCode::None;
    RunDeterministicBody(
        [&]() noexcept { error = AccumulateRows(rows, firstSample, sampleCount, data, cancel); });
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

ErrorCode CpuBackend::AccumulateRows(BakeRowRange rows, uint32 firstSample, uint32 sampleCount,
                                     BakeUnitData& data, const CancelToken& cancel) const noexcept {
    using namespace CpuBackend_cpp;
    const BakeScene& scene = trace_.Value().Scene();
    const BakeAllocation& allocation = scene.allocations[data.unit.allocation];
    const BakeInstance& instance = scene.instances[allocation.instance];
    const BakePathEstimator estimator(trace_.Value(), lighting_.Value(), rays_.Value());
    TexelJob job{.estimator = estimator,
                 .options = options_,
                 .points = {},
                 .open = {},
                 .component = trace_.Value().ComponentOf(allocation.instance),
                 .lod = instance.lod,
                 .firstSample = firstSample,
                 .sampleCount = sampleCount};
    const BakeTexelRect& rect = data.unit.rect;
    for (uint32 row = rows.begin; row < rows.end; ++row) {
        for (uint32 column = 0; column < rect.width; ++column) {
            const uint32 texel = row * rect.width + column;
            job.points = data.points.PointsOf(texel);
            if (job.points.IsEmpty()) {
                continue;
            }

            if (cancel.IsCancellationRequested()) {
                return ErrorCode::Cancelled;
            }

            // 단위를 어떻게 나눠도 같은 값이 나오게 할당 전체의 texel 번호를 쓴다.
            const uint32 seedTexel = (rect.y + row) * allocation.resolution + rect.x + column;
            for (uint32 hemisphere = 0; hemisphere < data.hemispheres; ++hemisphere) {
                const bool isFlipped = hemisphere != 0;
                const uint32 seed =
                    BakeTexelSeed(scene.settings.seed, instance.key, instance.subIndex,
                                  instance.lod, seedTexel, hemisphere);
                // 표본을 이어 더해도 같은 점을 쓴다. 남긴 것이 없으면 다시 고르고, seed가 같아 답도
                // 같다.
                uint8* const kept =
                    data.openPoints.IsEmpty()
                        ? nullptr
                        : &data.openPoints[static_cast<usize>(texel) * data.hemispheres +
                                           hemisphere];
                job.open = kept != nullptr && *kept != 0
                               ? UnpackBakeOpenPoints(*kept)
                               : FindOpenTexelPoints(trace_.Value(), rays_.Value(), job.points,
                                                     job.component, job.lod, isFlipped, seed);
                if (kept != nullptr) {
                    *kept = PackBakeOpenPoints(job.open);
                }

                data.overflowRays[row] += job.Run(seed, isFlipped, data.At(texel, hemisphere));
            }

            CountWork(options_);
        }
    }

    return ErrorCode::None;
}

Result<void> CpuBackend::AccumulateVolume(Span<const BakeVolumePoint> points, uint32 firstSample,
                                          uint32 sampleCount,
                                          Span<BakeVolumeAccumulator> accumulators,
                                          const CancelToken& cancel) noexcept {
    if (!rays_.HasValue()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (points.Size() != accumulators.Size() ||
        sampleCount > NumericLimits<uint32>::Max() - firstSample ||
        !CpuBackend_cpp::ArePointsAt(accumulators, firstSample)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ErrorCode error = ErrorCode::None;
    RunDeterministicBody([&]() noexcept {
        error = AccumulatePoints(points, firstSample, sampleCount, accumulators, cancel);
    });
    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

ErrorCode CpuBackend::AccumulatePoints(Span<const BakeVolumePoint> points, uint32 firstSample,
                                       uint32 sampleCount, Span<BakeVolumeAccumulator> accumulators,
                                       const CancelToken& cancel) const noexcept {
    using namespace CpuBackend_cpp;
    const BakeVolumeSampler sampler(trace_.Value(), lighting_.Value(), rays_.Value());
    for (usize index = 0; index < points.Size(); ++index) {
        if (cancel.IsCancellationRequested()) {
            return ErrorCode::Cancelled;
        }

        for (uint32 offset = 0; offset < sampleCount; ++offset) {
            sampler.Add(points[index], firstSample + offset, accumulators[index]);
            if ((offset + 1) % SamplesPerWork == 0) {
                CountWork(options_);
            }
        }

        CountWork(options_);
    }

    return ErrorCode::None;
}

Result<void> CpuBackend::TraceOccluders(Span<const BakeRay> rays, Span<float> distances,
                                        const CancelToken& cancel) noexcept {
    if (!rays_.HasValue()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (rays.Size() != distances.Size() || rays.Size() > BakeMaxRayBatch) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (cancel.IsCancellationRequested()) {
        return Result<void>::Failure(ErrorCode::Cancelled);
    }

    RunDeterministicBody([&]() noexcept {
        for (usize index = 0; index < rays.Size(); ++index) {
            distances[index] = rays_.Value().TraceOccluder(rays[index]);
        }
    });
    CpuBackend_cpp::CountWork(options_);
    return Result<void>::Success();
}

Result<void> CpuBackend::FindBuriedPoints(Span<const BakeBuriedProbe> probes, Span<uint8> isBuried,
                                          const CancelToken& cancel) noexcept {
    if (!rays_.HasValue()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (probes.Size() != isBuried.Size() || probes.Size() > BakeMaxProbeBatch) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (cancel.IsCancellationRequested()) {
        return Result<void>::Failure(ErrorCode::Cancelled);
    }

    RunDeterministicBody([&]() noexcept {
        for (usize index = 0; index < probes.Size(); ++index) {
            isBuried[index] = IsBakePointBuried(trace_.Value(), rays_.Value(), probes[index].start,
                                                probes[index].seed)
                                  ? 1
                                  : 0;
        }
    });
    CpuBackend_cpp::CountWork(options_);
    return Result<void>::Success();
}

Result<void> CpuBackend::CaptureSky(Span<const BakeSkyRay> rays, const BakeSkyMedium& medium,
                                    Span<BakeSkySample> samples,
                                    const CancelToken& cancel) noexcept {
    if (!rays_.HasValue()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (rays.Size() != samples.Size() || rays.Size() > BakeMaxRayBatch) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (cancel.IsCancellationRequested()) {
        return Result<void>::Failure(ErrorCode::Cancelled);
    }

    RunDeterministicBody([&]() noexcept {
        for (usize index = 0; index < rays.Size(); ++index) {
            samples[index] =
                TraceBakeSky(trace_.Value(), lighting_.Value(), rays_.Value(), medium, rays[index]);
        }
    });
    CpuBackend_cpp::CountWork(options_);
    return Result<void>::Success();
}

Result<UniquePtr<BakeBackend>> MakeCpuBackend(const CpuBackendOptions& options,
                                              Allocator& allocator) noexcept {
    if (options.budget == nullptr) {
        return Result<UniquePtr<BakeBackend>>::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<CpuBackend>::TryMake(allocator, options, allocator);
    if (!made) {
        return Result<UniquePtr<BakeBackend>>::Failure(made.Error());
    }

    return Result<UniquePtr<BakeBackend>>::Success(
        static_cast<UniquePtr<CpuBackend>&&>(made.Value()));
}

} // namespace rocks::ignis
