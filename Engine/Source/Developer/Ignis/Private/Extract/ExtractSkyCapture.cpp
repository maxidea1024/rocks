#include "Cache/BakeExtractCache.h"
#include "ExtractParallel.h"
#include "ExtractState.h"
#include "MakeStepCounter.h"
#include "SkyCaptureKey.h"
#include "SkyMaterialRow.h"
#include "SkyMaterials.h"
#include "SkyMedium.h"

#include <Core/Math/MathUtility.h>
#include <Core/Memory/UniquePtr.h>
#include <IgnisCore/Backend/BakeBackend.h>
#include <IgnisCore/Backend/BakeBudgetAllocator.h>
#include <IgnisCore/Backend/BakeMemoryBudget.h>
#include <IgnisCore/Backend/BakeSampleTotals.h>
#include <IgnisCore/Estimate/BakeGeometry.h>
#include <IgnisCore/Estimate/BakeLightSample.h>
#include <IgnisCore/Estimate/BakeSequence.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <IgnisCore/Texture/BakeCube.h>
#include <IgnisCpu/MakeCpuBackend.h>
#include <Platform/Atomics.h>
#include <StaticLighting/Lightmap/LightmapConstants.h>

// CapturedScene 하늘 cube 계산이다(Docs/Design/Ignis 14.12.4·14.12.5·14.13·14.14절).
namespace rocks::bake_extract {

namespace extract_sky_capture {

namespace {

// cube texel 값의 상한이다(half float의 가장 큰 값 — UE의 scratch cube).
constexpr float MaxTexel = 65504.0f;
// 표본열 seed의 몫이다: texel 안의 위치와 먼 표면의 반사광.
constexpr uint32 JitterStream = 0;
constexpr uint32 ReflectionStream = 1;

// texel 한 변의 표본 칸 수다. 전체 표본 수가 cube 크기와 거의 관계없게 한다.
uint32 SampleSide(uint32 resolution) noexcept {
    constexpr uint32 ReferenceResolution = 128;
    constexpr uint32 ReferenceSide = 8;
    constexpr uint32 MinSide = 2;
    return math::Clamp(ReferenceSide * ReferenceResolution / resolution, MinSide, ReferenceSide);
}

float ClampTexel(double value) noexcept {
    return value > 0.0 ? static_cast<float>(math::Min(value, static_cast<double>(MaxTexel))) : 0.0f;
}

// 추출한 장면을 하늘 capture용으로 잠시 바꾼다. 사라질 때 되돌린다. 큰 배열은 복사하지 않는다.
class CaptureScene {
public:
    CaptureScene(ExtractState& state, BakeScene& scene) noexcept
        : state_(&state), scene_(&scene), mobilities_(state.allocator),
          shadowChannels_(state.allocator), portals_(state.allocator) {
    }

    CaptureScene(const CaptureScene&) = delete;
    CaptureScene& operator=(const CaptureScene&) = delete;

    ~CaptureScene() {
        if (!isActive_) {
            return;
        }

        // 하늘 전용 광원은 조립한 순서로 뒤에 붙어 있다. 자리는 이미 있어 실패하지 않는다.
        for (usize index = bakedLights_; index < scene_->lights.Size(); ++index) {
            state_->skyOnlyLights[index - bakedLights_].light = Move(scene_->lights[index]);
        }

        while (scene_->lights.Size() > bakedLights_) {
            (void)scene_->lights.TryPopBack();
        }

        for (usize index = 0; index < bakedLights_; ++index) {
            scene_->lights[index].mobility = mobilities_[index];
        }

        scene_->shadowChannels = Move(shadowChannels_);
        scene_->portals = Move(portals_);
        scene_->sky = Move(sky_);
        scene_->settings = settings_;
    }

    // 보이는 점의 직접광은 Static 광원의 배율 없는 색을 쓴다(BakeLightUse::Direct). 그래서 모든
    // 광원을 Static으로 둔다. sky light는 자신이 찍는 표면을 비추지 않는다.
    Result<void> Apply() noexcept {
        const usize count = scene_->lights.Size() + state_->skyOnlyLights.Size();
        Array<int32> channels(state_->allocator);
        if (!mobilities_.TryReserve(scene_->lights.Size()) || !scene_->lights.TryReserve(count) ||
            !channels.TryReserve(count)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        isActive_ = true;
        bakedLights_ = scene_->lights.Size();
        for (BakeLight& light : scene_->lights) {
            (void)mobilities_.TryPushBack(light.mobility);
            light.mobility = BakeLightMobility::Static;
        }

        for (LightRecord& record : state_->skyOnlyLights) {
            (void)scene_->lights.TryPushBack(Move(record.light));
        }

        for (usize index = 0; index < count; ++index) {
            (void)channels.TryPushBack(NoShadowMapChannel);
        }

        shadowChannels_ = Move(scene_->shadowChannels);
        scene_->shadowChannels = Move(channels);
        portals_ = Move(scene_->portals);
        scene_->portals = Array<BakePortal>(state_->allocator);
        sky_ = Move(scene_->sky);
        scene_->sky.Reset();
        settings_ = scene_->settings;
        scene_->settings.environmentIntensity = 0.0f;
        return Result<void>::Success();
    }

private:
    ExtractState* state_;
    BakeScene* scene_;
    bool isActive_ = false;
    usize bakedLights_ = 0;
    Array<BakeLightMobility> mobilities_;
    Array<int32> shadowChannels_;
    Array<BakePortal> portals_;
    Optional<BakeSky> sky_;
    BakeSceneSettings settings_;
};

// 광선 묶음 하나의 작업 자료다. 번호는 모두 같다.
struct RayBatch {
    explicit RayBatch(Allocator& allocator) noexcept
        : rays(allocator), samples(allocator), points(allocator), luminance(allocator) {
    }

    // hasMaterials가 거짓이면 sky 재질의 자료는 비워 둔다.
    bool Resize(usize count, bool hasMaterials) noexcept {
        const usize pointCount = hasMaterials ? count : 0;
        return rays.TryResize(count) && samples.TryResize(count) && points.TryResize(pointCount) &&
               luminance.TryResize(pointCount);
    }

    Array<ignis::BakeSkyRay> rays;
    Array<ignis::BakeSkySample> samples;
    // sky 재질의 자리와 그 발광이다.
    Array<SkyMaterialPoint> points;
    Array<Vec3d> luminance;
};

class SkyCapture {
public:
    SkyCapture(ExtractState& state, BakeScene& scene) noexcept
        : state_(state), scene_(scene), record_(state.skies[0]),
          resolution_(record_.sky.resolution), medium_(state, resolution_), materials_(state),
          side_(SampleSide(resolution_)), position_(record_.position - scene.origin),
          rowErrors_(state.allocator), failures_(state.allocator) {
    }

    // hasTargets는 하늘에 찍는 물체가 있는지다. 간직한 cube의 key가 같으면 계산하지 않는다.
    Result<void> Run(bool hasTargets, const ContentHash& key) noexcept {
        if (state_.cache == nullptr) {
            return Compute(hasTargets);
        }

        Optional<CapturedSky>& kept = state_.cache->sky;
        if (kept.HasValue() && kept.Value().key == key) {
            const CapturedSky& sky = kept.Value();
            overflowRays_.Store<platform::MemoryOrder::Relaxed>(sky.overflowRays);
            rejectedSamples_.Store<platform::MemoryOrder::Relaxed>(sky.rejectedSamples);
            if (auto copied = scene_.sky.Value().faces.TryAppend(sky.faces.View()); !copied) {
                return copied;
            }

            return ReportSamples();
        }

        ++state_.cache->made.skies;
        if (auto computed = Compute(hasTargets); !computed || HasError(state_)) {
            return computed;
        }

        CapturedSky made(state_.allocator);
        made.key = key;
        made.overflowRays = overflowRays_.Load<platform::MemoryOrder::Relaxed>();
        made.rejectedSamples = rejectedSamples_.Load<platform::MemoryOrder::Relaxed>();
        if (auto copied = made.faces.TryAppend(scene_.sky.Value().faces.View()); !copied) {
            return copied;
        }

        kept.Emplace(Move(made));
        return Result<void>::Success();
    }

private:
    Result<void> Compute(bool hasTargets) noexcept {
        Array<LinearColor> faces(state_.allocator);
        const usize texels =
            static_cast<usize>(resolution_) * resolution_ * bake_texture::BakeCubeFaces;
        if (!faces.TryResize(texels) || !rowErrors_.TryResize(resolution_) ||
            !failures_.TryResize(resolution_)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const uint64 limit =
            ignis::ResolveBakeMemoryBudget(static_cast<uint64>(state_.cpuMemoryBudgetMiB) << 20);
        const uint64 cloudBytes = medium_.WorkingBytes(hasTargets);
        if (cloudBytes > limit) {
            return ReportBudget(state_.cloudMaterial.firstUser, state_.cloudMaterial.firstUserKey,
                                cloudBytes);
        }

        cloudBytes_ = cloudBytes;
        backendBytes_ = limit - cloudBytes;
        if (auto prepared = medium_.Prepare(); !prepared || HasError(state_)) {
            return prepared;
        }

        if (hasTargets) {
            if (auto prepared = materials_.Prepare(scene_, resolution_);
                !prepared || HasError(state_)) {
                return prepared;
            }
        }

        auto computed = hasTargets ? ComputeWithTargets(faces) : ComputeFaces(faces, nullptr);
        if (!computed || HasError(state_)) {
            return computed;
        }

        scene_.sky.Value().faces = Move(faces);
        return ReportSamples();
    }

    // 메모리가 모자란다(IGN019). bytes는 쓰고 있거나 필요한 양이다.
    Result<void> ReportBudget(ObjectHandle object, const LightBakeKey& key, uint64 bytes) noexcept {
        return AddDiagnostic(state_, IgnisDiagnosticCode::CpuMemoryBudgetExceeded,
                             IgnisDiagnosticSeverity::Error, object, key, bytes);
    }

    Result<void> ComputeWithTargets(Array<LinearColor>& faces) noexcept {
        ignis::BakeMemoryBudget budget(backendBytes_);
        ignis::BakeBudgetAllocator allocator(state_.allocator, budget);
        CaptureScene capture(state_, scene_);
        if (auto applied = capture.Apply(); !applied) {
            return applied;
        }

        medium_.BindLights(scene_.lights.View(), scene_.origin);

        Result<void> computed = Result<void>::Success();
        {
            auto backend = ignis::MakeCpuBackend({.scheduler = state_.scheduler, .budget = &budget},
                                                 allocator);
            computed = backend ? backend.Value()->Prepare(scene_, state_.cancel)
                               : Result<void>::Failure(backend.Error());
            if (computed) {
                computed = ComputeFaces(faces, backend.Value().Get());
            }
        }

        if (computed || computed.Error() != ErrorCode::OutOfMemory || !budget.WasRefused()) {
            return computed;
        }

        return ReportBudget(record_.component, record_.sky.key,
                            cloudBytes_ + budget.RefusedUsedBytes());
    }

    // 구름 기둥이 한 면의 것만 있으므로 면을 차례로 한다.
    Result<void> ComputeFaces(Array<LinearColor>& faces, ignis::BakeBackend* backend) noexcept {
        ProgressScope progress(bake_texture::BakeCubeFaces);
        for (uint32 face = 0; face < bake_texture::BakeCubeFaces; ++face) {
            progress.EnterStep();
            if (auto begun = medium_.BeginFace(face, backend != nullptr);
                !begun || HasError(state_)) {
                return begun;
            }

            materials_.SetView(medium_.Air().Camera(), medium_.Air());
            ProgressCounter counter = MakeStepCounter(progress, resolution_);
            auto computed = RunExtractTasks(state_, resolution_, [&](usize y) noexcept {
                const usize row = static_cast<usize>(face) * resolution_ + y;
                const Span<LinearColor> texels(faces.Data() + row * resolution_, resolution_);
                rowErrors_[y] = ComputeRow(static_cast<uint32>(row), texels, backend);
                counter.Add();
                return rowErrors_[y];
            });
            if (!computed) {
                return FinishFailure(computed);
            }
        }

        return Result<void>::Success();
    }

    // sky 재질을 평가하지 못했으면 진단으로 내고 성공을 돌려준다.
    Result<void> FinishFailure(const Result<void>& failed) noexcept {
        const ErrorCode error = failed.Error();
        if (error == ErrorCode::OutOfMemory || error == ErrorCode::Cancelled) {
            return Result<void>::Failure(error);
        }

        // 돌려받은 오류는 실패한 첫 줄의 것이다. 다른 줄이 재질에서 실패했어도 그 줄의 까닭을 낸다.
        for (uint32 row = 0; row < resolution_; ++row) {
            if (rowErrors_[row] == ErrorCode::None) {
                continue;
            }

            return failures_[row].HasValue() ? materials_.Report(failures_[row].Value())
                                             : Result<void>::Failure(error);
        }

        return Result<void>::Failure(error);
    }

    // 면 안의 자리((x + offset) / 한 변)가 가리키는 방향이다.
    Vec3d DirectionOf(uint32 row, double x, double y) const noexcept {
        const double step = 2.0 / resolution_;
        return bake_texture::BakeCubeDirection(row / resolution_, x * step - 1.0, y * step - 1.0)
            .NormalizedOr(Vec3d::UnitX());
    }

    // row는 면 × 한 변 + 줄이다.
    ErrorCode ComputeRow(uint32 row, Span<LinearColor> texels,
                         ignis::BakeBackend* backend) noexcept {
        if (state_.cancel.IsCancellationRequested()) {
            return ErrorCode::Cancelled;
        }

        ignis::RunDeterministicBody([&]() noexcept {
            const double y = row % resolution_ + 0.5;
            for (uint32 x = 0; x < resolution_; ++x) {
                const Vec3d sky = medium_.Background(DirectionOf(row, x + 0.5, y));
                texels[x] = LinearColor(static_cast<float>(sky.x), static_cast<float>(sky.y),
                                        static_cast<float>(sky.z), 1.0f);
            }
        });
        if (backend != nullptr) {
            if (const ErrorCode error = AddTargets(row, texels, *backend);
                error != ErrorCode::None) {
                return error;
            }
        }

        ignis::RunDeterministicBody([&]() noexcept { FinishRow(row, texels); });
        return ErrorCode::None;
    }

    // texel의 하늘값 앞에 먼 표면을 놓는다.
    ErrorCode AddTargets(uint32 row, Span<LinearColor> texels,
                         ignis::BakeBackend& backend) noexcept {
        const uint32 perTexel = side_ * side_;
        const uint32 texelsPerBatch = ignis::BakeMaxRayBatch / perTexel;
        RayBatch batch(state_.allocator);
        SkyMaterialRow materials(materials_);
        const usize capacity =
            static_cast<usize>(math::Min(texelsPerBatch, resolution_)) * perTexel;
        if (!batch.Resize(capacity, !materials_.IsEmpty())) {
            return ErrorCode::OutOfMemory;
        }

        for (uint32 first = 0; first < resolution_; first += texelsPerBatch) {
            const uint32 count = math::Min(texelsPerBatch, resolution_ - first);
            const usize total = static_cast<usize>(count) * perTexel;
            ignis::RunDeterministicBody([&]() noexcept {
                for (uint32 index = 0; index < count; ++index) {
                    MakeRays(row, first + index, index * perTexel, batch);
                }
            });
            const auto captured = backend.CaptureSky(
                Span<const ignis::BakeSkyRay>(batch.rays.Data(), total), medium_,
                Span<ignis::BakeSkySample>(batch.samples.Data(), total), state_.cancel);
            if (!captured) {
                return captured.Error();
            }

            if (!materials_.IsEmpty()) {
                if (auto evaluated = EvaluateMaterials(materials, batch, total); !evaluated) {
                    failures_[row % resolution_] = materials.Failure();
                    return evaluated.Error();
                }
            }

            ignis::RunDeterministicBody([&]() noexcept {
                for (uint32 index = 0; index < count; ++index) {
                    AddSamples(batch, index * perTexel, texels[first + index]);
                }
            });
        }

        return ErrorCode::None;
    }

    // sky 재질에 닿은 표본의 발광을 구한다.
    Result<void> EvaluateMaterials(SkyMaterialRow& materials, RayBatch& batch,
                                   usize total) const noexcept {
        for (usize index = 0; index < total; ++index) {
            batch.points[index].backdrop = batch.samples[index].backdrop;
        }

        return materials.Evaluate(Span<const SkyMaterialPoint>(batch.points.Data(), total),
                                  Span<Vec3d>(batch.luminance.Data(), total));
    }

    // texel을 정사각 칸으로 나눠 칸마다 광선 하나를 만든다. first는 texel의 첫 표본 번호다.
    void MakeRays(uint32 row, uint32 x, usize first, RayBatch& batch) const noexcept {
        const uint32 texel = row * resolution_ + x;
        const uint64 seed = scene_.settings.seed;
        const LightBakeKey& key = record_.sky.key;
        const uint32 jitterSeed = ignis::BakeTexelSeed(seed, key, 0, 0, texel, JitterStream);
        const uint32 reflectionSeed =
            ignis::BakeTexelSeed(seed, key, 0, 0, texel, ReflectionStream);
        for (uint32 index = 0; index < side_ * side_; ++index) {
            const ignis::BakeSample4 jitter = ignis::BakeSequence(jitterSeed, index).Next4D();
            const double cellX = (index % side_ + static_cast<double>(jitter.x)) / side_;
            const double cellY = (index / side_ + static_cast<double>(jitter.y)) / side_;
            const Vec2d place(x + cellX, row % resolution_ + cellY);
            const Vec3d direction = DirectionOf(row, place.x, place.y);
            if (!batch.points.IsEmpty()) {
                batch.points[first + index].position = place;
            }

            const double axis = math::Max(
                math::Abs(direction.x), math::Max(math::Abs(direction.y), math::Abs(direction.z)));
            ignis::BakeSkyRay& out = batch.rays[first + index];
            out = ignis::BakeSkyRay();
            out.ray.origin = Vec3(static_cast<float>(position_.x), static_cast<float>(position_.y),
                                  static_cast<float>(position_.z));
            out.ray.direction =
                Vec3(static_cast<float>(direction.x), static_cast<float>(direction.y),
                     static_cast<float>(direction.z));
            // 면의 카메라 근평면이 문턱에 있다(UE — 가장 큰 축까지의 거리).
            out.ray.minDistance = static_cast<float>(record_.distanceThreshold / axis);
            out.ray.maxDistance = ignis::BakeInfiniteDistance;
            out.seed = reflectionSeed;
            out.sampleIndex = index;
            out.isEmissiveOnly = record_.emissiveOnly;
        }
    }

    // first부터의 표본 perTexel개를 texel(먼 표면이 없는 하늘)에 놓는다.
    void AddSamples(const RayBatch& batch, usize first, LinearColor& texel) noexcept {
        const Vec3d background(texel.r, texel.g, texel.b);
        const usize perTexel = static_cast<usize>(side_) * side_;
        Vec3d sum;
        uint32 valid = 0;
        uint64 overflow = 0;
        for (usize index = first; index < first + perTexel; ++index) {
            const ignis::BakeSkySample& sample = batch.samples[index];
            overflow += sample.overflowRays;
            if (!sample.isValid) {
                continue;
            }

            const Vec3d sky = sample.backdrop.IsHit()
                                  ? medium_.CoverSky(Vec3d(batch.rays[index].ray.direction),
                                                     batch.luminance[index])
                                  : background;
            const Vec3d transmittance(sample.transmittance);
            sum = sum + Vec3d(sample.radiance) +
                  Vec3d(sky.x * transmittance.x, sky.y * transmittance.y, sky.z * transmittance.z);
            ++valid;
        }

        overflowRays_.FetchAdd<platform::MemoryOrder::Relaxed>(overflow);
        rejectedSamples_.FetchAdd<platform::MemoryOrder::Relaxed>(perTexel - valid);
        const Vec3d mean = valid > 0 ? sum / valid : Vec3d();
        texel = LinearColor(static_cast<float>(mean.x), static_cast<float>(mean.y),
                            static_cast<float>(mean.z), 1.0f);
    }

    // 하반구 색을 섞고 범위를 자른다. 회전은 없다(UE ReflectionEnvironmentShaders.usf:75–83).
    void FinishRow(uint32 row, Span<LinearColor> texels) const noexcept {
        const double y = row % resolution_ + 0.5;
        const LinearColor& lower = record_.sky.lowerHemisphereColor;
        for (uint32 x = 0; x < resolution_; ++x) {
            LinearColor& texel = texels[x];
            if (record_.sky.lowerHemisphereIsBlack && DirectionOf(row, x + 0.5, y).z < 0.0) {
                texel.r += (lower.r - texel.r) * lower.a;
                texel.g += (lower.g - texel.g) * lower.a;
                texel.b += (lower.b - texel.b) * lower.a;
            }

            texel =
                LinearColor(ClampTexel(texel.r), ClampTexel(texel.g), ClampTexel(texel.b), 1.0f);
        }
    }

    // 버린 표본(IGN020)과 층이 넘친 광선(IGN022)이다. 심각도의 규칙은 worker와 같다.
    Result<void> ReportSamples() noexcept {
        const uint64 rejected = rejectedSamples_.Load<platform::MemoryOrder::Relaxed>();
        const uint64 overflow = overflowRays_.Load<platform::MemoryOrder::Relaxed>();
        const uint64 total = static_cast<uint64>(resolution_) * resolution_ *
                             bake_texture::BakeCubeFaces * side_ * side_;
        if (rejected > 0) {
            const auto severity = rejected > total / ignis::BakeRejectedWarningDivisor
                                      ? IgnisDiagnosticSeverity::Warning
                                      : IgnisDiagnosticSeverity::Info;
            if (auto added = AddDiagnostic(state_, IgnisDiagnosticCode::SamplesDiscarded, severity,
                                           record_.component, record_.sky.key, rejected);
                !added) {
                return added;
            }
        }

        if (overflow == 0) {
            return Result<void>::Success();
        }

        return AddDiagnostic(state_, IgnisDiagnosticCode::TranslucentLayersExceeded,
                             IgnisDiagnosticSeverity::Info, record_.component, record_.sky.key,
                             overflow);
    }

    ExtractState& state_;
    BakeScene& scene_;
    const SkyRecord& record_;
    uint32 resolution_;
    SkyMedium medium_;
    // 먼 표면이 있을 때만 준비한다.
    SkyMaterials materials_;
    uint32 side_;
    // 구름이 쓰는 byte와, 그것을 뺀 백엔드의 몫이다.
    uint64 cloudBytes_ = 0;
    uint64 backendBytes_ = 0;
    // 장면 원점 기준의 sky light 위치다.
    Vec3d position_;
    // 면의 줄마다 sky 재질의 평가 실패다.
    // 지금 면의 줄마다의 오류와, 재질을 평가하지 못한 줄의 까닭이다.
    Array<ErrorCode> rowErrors_;
    Array<Optional<SkyMaterialFailure>> failures_;
    platform::Atomic<uint64> overflowRays_{0};
    platform::Atomic<uint64> rejectedSamples_{0};
};

// 하늘에만 쓰는 기록의 상수 블록을 평가한다(지문도 읽는다).
Result<void> PrepareConstants(ExtractState& state, MaterialRecord& record) noexcept {
    auto evaluated = EvaluateMaterialConstants(state, record);
    if (evaluated || evaluated.Error() == ErrorCode::OutOfMemory) {
        return evaluated;
    }

    return AddMaterialDiagnostic(state, record, IgnisDiagnosticCode::MaterialTranslationFailed,
                                 IgnisDiagnosticSeverity::Error, MaterialContractViolation, Guid{});
}

Result<void> PrepareSkyMaterials(ExtractState& state) noexcept {
    for (MaterialRecord& record : state.skyMaterials) {
        if (auto prepared = PrepareConstants(state, record); !prepared) {
            return prepared;
        }
    }

    return Result<void>::Success();
}

// 구름의 상수 블록을 평가하고, 다르게 보이는 설정을 알린다.
Result<void> PrepareCloud(ExtractState& state) noexcept {
    if (auto prepared = PrepareConstants(state, state.cloudMaterial); !prepared) {
        return prepared;
    }

    // 렌더러는 대기 광원 0의 불투명 그림자만 구름에 드리운다(결정 IGD92).
    const DirectionalRecord* sun = state.atmosphereSuns[0];
    if (sun == nullptr || !sun->desc.castShadows || !sun->desc.castShadowsOnClouds) {
        return Result<void>::Success();
    }

    return AddDiagnostic(state, IgnisDiagnosticCode::SkyCloudPartlyIgnored,
                         IgnisDiagnosticSeverity::Warning, sun->component, sun->key,
                         CloudIgnoresOpaqueShadow);
}

} // namespace

} // namespace extract_sky_capture

Result<void> CaptureSky(ExtractState& state, BakeExtractResult& out) noexcept {
    BakeScene& scene = out.scene;
    if (!state.CapturesSky() || !scene.sky.HasValue()) {
        return Result<void>::Success();
    }

    // Error가 있으면 재질의 값이 없을 수 있다.
    if (!HasError(state)) {
        if (auto prepared = extract_sky_capture::PrepareSkyMaterials(state); !prepared) {
            return prepared;
        }
    }

    if (state.cloud.present && !HasError(state)) {
        if (auto prepared = extract_sky_capture::PrepareCloud(state); !prepared) {
            return prepared;
        }
    }

    bool hasTargets = false;
    for (const BakeInstance& instance : scene.instances) {
        hasTargets =
            hasTargets || ignis::HasBakeInstanceFlag(instance, BakeInstanceFlags::SkyCapture);
    }

    const SkyRecord& record = state.skies[0];
    if (!hasTargets && !state.atmosphere.present && !state.fog.present && !state.cloud.present) {
        if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::SkyCaptureEmpty,
                                       IgnisDiagnosticSeverity::Warning, record.component,
                                       record.sky.key, 0);
            !added) {
            return added;
        }
    }

    // 표면이 없으면 먼 기하의 색을 알 수 없다.
    if (HasError(state) || !state.evaluateSurfaces) {
        return Result<void>::Success();
    }

    ContentHash key{};
    if (state.cache != nullptr) {
        auto made = SkyCaptureKey(state, out, hasTargets);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        key = made.Value();
    }

    return extract_sky_capture::SkyCapture(state, scene).Run(hasTargets, key);
}

} // namespace rocks::bake_extract
