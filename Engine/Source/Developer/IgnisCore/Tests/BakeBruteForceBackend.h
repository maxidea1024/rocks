#pragma once

#include <Core/Optional.h>
#include <IgnisCore/Volume/BakeVolumeSampler.h>
#include <IgnisCore/Backend/BakeBackend.h>
#include <IgnisCore/Estimate/BakeLighting.h>
#include <IgnisCore/Estimate/BakeOpenPoints.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <IgnisCore/Sky/TraceBakeSky.h>

#include "BakeBruteForceQuery.h"

namespace rocks::ignis::test {

// 전수 교차로 답하는 백엔드다. 정적 그림자의 식(IgnisCore)만 가속 구조 없이 시험한다. 누적은 하지
// 않는다. 쏜 가림 광선의 수를 센다.
class BakeBruteForceBackend final : public BakeBackend {
public:
    explicit BakeBruteForceBackend(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    BakeBackendKind Kind() const noexcept override {
        return BakeBackendKind::Cpu;
    }

    uint32 Version() const noexcept override {
        return 1;
    }

    Result<void> Prepare(const BakeScene& scene, const CancelToken&) noexcept override {
        auto trace = BakeTraceScene::TryMake(scene, *allocator_);
        if (!trace) {
            return Result<void>::Failure(trace.Error());
        }

        trace_.Emplace(static_cast<BakeTraceScene&&>(trace.Value()));
        return Result<void>::Success();
    }

    Result<void> Accumulate(BakeRowRange, uint32, uint32, BakeUnitData&,
                            const CancelToken&) noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<void> AccumulateVolume(Span<const BakeVolumePoint> points, uint32 firstSample,
                                  uint32 sampleCount, Span<BakeVolumeAccumulator> accumulators,
                                  const CancelToken&) noexcept override {
        auto lighting = BakeLighting::TryMake(trace_.Value().Scene(), *allocator_);
        if (!lighting || points.Size() != accumulators.Size()) {
            return Result<void>::Failure(lighting ? ErrorCode::InvalidArgument : lighting.Error());
        }

        const BakeBruteForceQuery query(trace_.Value());
        RunDeterministicBody([&]() noexcept {
            const BakeVolumeSampler sampler(trace_.Value(), lighting.Value(), query);
            for (usize index = 0; index < points.Size(); ++index) {
                for (uint32 offset = 0; offset < sampleCount; ++offset) {
                    sampler.Add(points[index], firstSample + offset, accumulators[index]);
                }
            }
        });
        return Result<void>::Success();
    }

    const BakeTraceScene& TraceScene() const noexcept override {
        return trace_.Value();
    }

    Result<void> TraceOccluders(Span<const BakeRay> rays, Span<float> distances,
                                const CancelToken& cancel) noexcept override {
        if (rays.Size() != distances.Size() || rays.Size() > BakeMaxRayBatch) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (cancel.IsCancellationRequested()) {
            return Result<void>::Failure(ErrorCode::Cancelled);
        }

        const BakeBruteForceQuery query(trace_.Value());
        RunDeterministicBody([&]() noexcept {
            for (usize index = 0; index < rays.Size(); ++index) {
                distances[index] = query.TraceOccluder(rays[index]);
            }
        });
        occluderRays_ += rays.Size();
        return Result<void>::Success();
    }

    Result<void> FindBuriedPoints(Span<const BakeBuriedProbe> probes, Span<uint8> isBuried,
                                  const CancelToken&) noexcept override {
        if (probes.Size() != isBuried.Size() || probes.Size() > BakeMaxProbeBatch) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const BakeBruteForceQuery query(trace_.Value());
        RunDeterministicBody([&]() noexcept {
            for (usize index = 0; index < probes.Size(); ++index) {
                isBuried[index] = IsBakePointBuried(trace_.Value(), query, probes[index].start,
                                                    probes[index].seed)
                                      ? 1
                                      : 0;
            }
        });
        return Result<void>::Success();
    }

    Result<void> CaptureSky(Span<const BakeSkyRay> rays, const BakeSkyMedium& medium,
                            Span<BakeSkySample> samples,
                            const CancelToken& cancel) noexcept override {
        if (rays.Size() != samples.Size() || rays.Size() > BakeMaxRayBatch) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (cancel.IsCancellationRequested()) {
            return Result<void>::Failure(ErrorCode::Cancelled);
        }

        auto lighting = BakeLighting::TryMake(trace_.Value().Scene(), *allocator_);
        if (!lighting) {
            return Result<void>::Failure(lighting.Error());
        }

        const BakeBruteForceQuery query(trace_.Value());
        RunDeterministicBody([&]() noexcept {
            for (usize index = 0; index < rays.Size(); ++index) {
                samples[index] =
                    TraceBakeSky(trace_.Value(), lighting.Value(), query, medium, rays[index]);
            }
        });
        return Result<void>::Success();
    }

    uint64 OccluderRays() const noexcept {
        return occluderRays_;
    }

private:
    Allocator* allocator_;
    Optional<BakeTraceScene> trace_;
    uint64 occluderRays_ = 0;
};

} // namespace rocks::ignis::test
