#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderHeterogeneousVolumeDesc.h>
#include <RenderData/SceneChangeList.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/RenderHeterogeneousVolumeTable.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererSettings.h>
#include <TestSupport/Test.h>

// HV1 시험이다(Docs/Design/Renderer 47.5a절): bounds·최소 voxel, step 크기·수, box 교차, CPU 참조
// 적분(발광·산란 = 등비 합 해석 해, 그림자·불투명 멈춤), 장면 표, 설정 CVar. HV2(47.5b절): 자기
// 그림자 행진, 켜는 조건, 광원 bounds 판정·모음, view 목록 정렬. HV3(47.5c절): 캐시 방식·해상도,
// 광원 경계 구·voxel 범위, 그림자 bias, CPU 참조 캐시. HV5(47.5d절): 안개 방식, 축소 배율·크기,
// 업샘플 계획, holdout·구 반경, CLOD, 깊이 정렬 끔, 설정 CVar.
namespace rocks::test {

namespace heterogeneous_volume_tests_file {

using platform::PlatformMath;
using render::HeterogeneousVolumeBounds;
using render::HeterogeneousVolumeHit;
using render::HeterogeneousVolumeReferenceMedium;
using render::HeterogeneousVolumeReferenceResult;
using render::HeterogeneousVolumeSteps;
using render::RenderHeterogeneousVolumeAdd;
using render::RenderHeterogeneousVolumeDesc;
using render::RenderHeterogeneousVolumeId;
using render::RenderHeterogeneousVolumeTable;
using render::RenderHeterogeneousVolumeUpdate;
using render::SceneChangeList;

// 참조 적분 대조 허용 오차(상대 — float 누적)다.
constexpr double ReferenceTolerance = 1.0e-4;
constexpr uint64 DoubleInfinityBits = 0x7FF0000000000000ull;

// Error 로그를 세는 sink다(Manual 모드에서 Pump로 받는다).
class VolumeErrorCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        errors += event.level == LogLevel::Error ? 1u : 0u;
        return Result<void>::Success();
    }

    uint32 errors = 0;
};

struct VolumeCapturedErrors {
    VolumeCapturedErrors() noexcept : logs(allocator, MakeConfig()) {
        if (!logs.Start() || !logs.AddSink(counter)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Errors() noexcept {
        (void)logs.Pump();
        return counter.errors;
    }

    SystemAllocator allocator;
    VolumeErrorCounter counter;
    LogSystem logs;
};

bool VolumeNear(double actual, double expected, double relative) noexcept {
    return math::Abs(actual - expected) <= relative * math::Max(math::Abs(expected), 1.0e-12);
}

RenderHeterogeneousVolumeId VolumeId(uint32 index, uint32 generation = 1) noexcept {
    return RenderHeterogeneousVolumeId{SlotHandle{index, generation}};
}

RenderHeterogeneousVolumeDesc VolumeAt(const Vec3d& location) noexcept {
    RenderHeterogeneousVolumeDesc desc;
    desc.localToWorld = Mat4d::Translation(location);
    return desc;
}

void ApplyVolumes(RenderHeterogeneousVolumeTable& table, const SceneChangeList& changes) noexcept {
    REQUIRE(table.Reserve(changes));
    table.Apply(changes);
}

// 같은 길이 step N개의 등비 합 Σ_{i<N} exp(−σ s i) × s다(단계 적분의 해석 값).
double GeometricSum(double sigma, double step, uint32 count) noexcept {
    const double ratio = PlatformMath::Exp(-sigma * step);
    return step * (1.0 - PlatformMath::Exp(-sigma * step * count)) / (1.0 - ratio);
}

// 시험 view(원점, +X를 본다, 90°)다.
render::ViewDesc PerspectiveDesc() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(1280, 720);
    desc.bufferSize = IntVec2(1280, 720);
    return desc;
}

render::RenderView MakeVolumeView() noexcept {
    return render::MakeRenderView(PerspectiveDesc()).Value();
}

render::RenderLightId LightId(uint32 index) noexcept {
    return render::RenderLightId{SlotHandle{index, 1}};
}

render::RenderLightDesc PointAt(const Vec3d& position, double radius) noexcept {
    render::RenderLightDesc desc;
    desc.kind = render::RenderLightKind::Point;
    desc.position = position;
    desc.color = Vec3d(1.0, 1.0, 1.0);
    desc.attenuationRadius = radius;
    return desc;
}

render::RenderLightDesc SpotAt(const Vec3d& position, const Vec3d& facing, double radius,
                               double outerDegrees) noexcept {
    render::RenderLightDesc desc = PointAt(position, radius);
    desc.kind = render::RenderLightKind::Spot;
    desc.direction = -facing;
    desc.cosOuterCone = static_cast<float>(math::Cos(math::DegreesToRadians(outerDegrees)));
    desc.invCosConeDifference = 10.0f;
    return desc;
}

} // namespace heterogeneous_volume_tests_file

using namespace heterogeneous_volume_tests_file;

// local bounds는 해상도 ÷ 2(pivot이면 중심 0)이고, world bounds는 instance → local → world 변환의
// AABB다(90° 회전이면 축이 바뀐다). 최소 voxel은 2 × world 반 크기 ÷ 해상도의 최소(하한 0.001)다.
TEST(Renderer_HeterogeneousVolumeBounds) {
    const HeterogeneousVolumeBounds corner =
        render::HeterogeneousVolumeLocalBounds(IntVec3(128, 64, 32), false);
    CHECK(corner.extent.x == 64.0 && corner.extent.y == 32.0 && corner.extent.z == 16.0);
    CHECK(corner.origin.x == 64.0 && corner.origin.y == 32.0 && corner.origin.z == 16.0);
    const HeterogeneousVolumeBounds centered =
        render::HeterogeneousVolumeLocalBounds(IntVec3(128, 64, 32), true);
    CHECK(centered.origin.x == 0.0 && centered.origin.y == 0.0 && centered.origin.z == 0.0);

    const HeterogeneousVolumeBounds same =
        render::HeterogeneousVolumeWorldBounds(centered, Mat4d::Identity(), Mat4d::Identity());
    CHECK(VolumeNear(same.extent.x, 64.0, 1.0e-12) && VolumeNear(same.extent.y, 32.0, 1.0e-12));

    // scale 2 instance 다음 world 이동이다(A × B는 A 먼저).
    const HeterogeneousVolumeBounds moved = render::HeterogeneousVolumeWorldBounds(
        centered, Mat4d::Scale(Vec3d(2.0, 2.0, 2.0)), Mat4d::Translation(Vec3d(100.0, 0.0, 0.0)));
    CHECK(VolumeNear(moved.origin.x, 100.0, 1.0e-12) &&
          VolumeNear(moved.extent.x, 128.0, 1.0e-12) && VolumeNear(moved.extent.z, 32.0, 1.0e-12));
    const HeterogeneousVolumeBounds turned = render::HeterogeneousVolumeWorldBounds(
        centered, Mat4d::Identity(),
        Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::HalfPi<double>).ToMatrix());
    CHECK(VolumeNear(turned.extent.x, 32.0, 1.0e-9) && VolumeNear(turned.extent.y, 64.0, 1.0e-9));

    CHECK(render::HeterogeneousVolumeMinimumVoxelSize(Vec3d(64.0, 32.0, 16.0),
                                                      IntVec3(128, 64, 32)) == 1.0f);
    CHECK(render::HeterogeneousVolumeMinimumVoxelSize(Vec3d(64.0, 64.0, 64.0),
                                                      IntVec3(128, 128, 32)) == 1.0f);
    CHECK(render::HeterogeneousVolumeMinimumVoxelSize(Vec3d(1.0e-6, 1.0, 1.0), IntVec3(1, 1, 1)) ==
          render::HeterogeneousVolumeMinVoxelSize);
}

// 고정 step(> 0)은 그대로(하한 0.01), 아니면 반 voxel을 광선 방향으로 나눈 축별 t의 최소 × 계수다.
TEST(Renderer_HeterogeneousVolumeStepSize) {
    const Vec3 extent(64.0f, 64.0f, 64.0f);
    const IntVec3 resolution(128, 128, 128);
    CHECK(render::HeterogeneousVolumeStepSize(Vec3(1.0f, 0.0f, 0.0f), 3.0f, 1.0f, extent,
                                              resolution) == 3.0f);
    CHECK(render::HeterogeneousVolumeStepSize(Vec3(1.0f, 0.0f, 0.0f), 0.001f, 1.0f, extent,
                                              resolution) ==
          render::HeterogeneousVolumeMinStepSize);
    // 반 voxel 0.5다(UE 반 크기 ÷ 해상도).
    CHECK(render::HeterogeneousVolumeStepSize(Vec3(1.0f, 0.0f, 0.0f), -1.0f, 1.0f, extent,
                                              resolution) == 0.5f);
    CHECK(render::HeterogeneousVolumeStepSize(Vec3(0.0f, -1.0f, 0.0f), 0.0f, 2.0f, extent,
                                              resolution) == 1.0f);
    const float diagonal = 1.0f / PlatformMath::Sqrt(3.0f);
    CHECK(VolumeNear(render::HeterogeneousVolumeStepSize(Vec3(diagonal, diagonal, diagonal), -1.0f,
                                                         1.0f, extent, resolution),
                     0.5 * PlatformMath::Sqrt(3.0), 1.0e-6));
    // 축마다 voxel이 달라도 가장 짧은 t다.
    CHECK(render::HeterogeneousVolumeStepSize(Vec3(1.0f, 0.0f, 0.0f), -1.0f, 1.0f,
                                              Vec3(64.0f, 8.0f, 8.0f),
                                              IntVec3(16, 128, 128)) == 4.0f);
}

// 대각선 ÷ step이 최대 수를 넘으면 step = 대각선 ÷ 최대, 수 = max(ceil(구간 ÷ step), 1)이다.
TEST(Renderer_HeterogeneousVolumeStepCount) {
    const Vec3 extent(64.0f, 64.0f, 64.0f);
    const HeterogeneousVolumeSteps fits =
        render::HeterogeneousVolumeStepCount(0.0f, 128.0f, 0.5f, extent, 512);
    CHECK(fits.stepSize == 0.5f && fits.count == 256);
    const HeterogeneousVolumeSteps capped =
        render::HeterogeneousVolumeStepCount(0.0f, 128.0f, 0.5f, extent, 100);
    const double diagonal = 128.0 * PlatformMath::Sqrt(3.0);
    CHECK(VolumeNear(capped.stepSize, diagonal / 100.0, 1.0e-6));
    CHECK(capped.count == static_cast<uint32>(PlatformMath::CeilToInt32(128.0f / capped.stepSize)));
    CHECK(render::HeterogeneousVolumeStepCount(5.0f, 5.0f, 0.5f, extent, 512).count == 1);
}

// 밖에서 들어오는 광선은 (진입, 출구), 안의 원점은 tMin 0, 빗나감·평행 밖은 없음이다.
TEST(Renderer_HeterogeneousVolumeBoxIntersection) {
    const Vec3 origin(0.0f, 0.0f, 0.0f);
    const Vec3 extent(10.0f, 10.0f, 10.0f);
    const HeterogeneousVolumeHit outside = render::IntersectHeterogeneousVolumeBox(
        Vec3(-30.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f), origin, extent);
    CHECK(outside.hit && outside.tMin == 20.0f && outside.tMax == 40.0f);
    const HeterogeneousVolumeHit inside = render::IntersectHeterogeneousVolumeBox(
        Vec3(5.0f, 0.0f, 0.0f), Vec3(-1.0f, 0.0f, 0.0f), origin, extent);
    CHECK(inside.hit && inside.tMin == 0.0f && inside.tMax == 15.0f);
    CHECK(!render::IntersectHeterogeneousVolumeBox(Vec3(-30.0f, 20.0f, 0.0f),
                                                   Vec3(1.0f, 0.0f, 0.0f), origin, extent)
               .hit);
    CHECK(!render::IntersectHeterogeneousVolumeBox(Vec3(30.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                                                   origin, extent)
               .hit);
}

// 상수 매질의 단계 적분이 등비 합과 같다: 발광 = e × Σ s T_i, 그림자 없는 산란 = L × a × σ /(4π) ×
// Σ s T_i, 투과율 = exp(−σ L). 그림자를 켜면 어두워지고, 불투명하면 일찍 멈춰 T = 0이다.
TEST(Renderer_HeterogeneousVolumeReference) {
    const Vec3 boundsOrigin(0.0f, 0.0f, 0.0f);
    const Vec3 extent(50.0f, 50.0f, 50.0f);
    const Vec3 rayOrigin(-100.0f, 0.0f, 0.0f);
    const Vec3 rayDirection(1.0f, 0.0f, 0.0f);
    const HeterogeneousVolumeSteps steps{1.0f, 100};
    constexpr double sigma = 0.01;
    // 그림자 step = 반 voxel 0.5 × 계수 2 = 1이라 광원 쪽 구간 50이 50 step으로 나뉜다.
    render::HeterogeneousVolumeReferenceShadow shadow;
    shadow.resolution = IntVec3(100, 100, 100);

    HeterogeneousVolumeReferenceMedium emissive;
    emissive.extinction = Vec3(0.01f, 0.01f, 0.01f);
    emissive.emission = Vec3(1.0f, 2.0f, 0.0f);
    const HeterogeneousVolumeReferenceResult glow = render::EvaluateHeterogeneousVolumeBox(
        rayOrigin, rayDirection, boundsOrigin, extent, emissive, steps, 0.0f, shadow);
    const double sum = GeometricSum(sigma, 1.0, 100);
    CHECK(glow.steps == 100);
    CHECK(VolumeNear(glow.radiance.x, sum, ReferenceTolerance) &&
          VolumeNear(glow.radiance.y, 2.0 * sum, ReferenceTolerance) && glow.radiance.z == 0.0f);
    CHECK(VolumeNear(glow.transmittance.x, PlatformMath::Exp(-sigma * 100.0), ReferenceTolerance));
    // 연속 해 e(1 − e^(−σL))/σ와는 단계 오차(1% 안)만큼 다르다.
    CHECK(VolumeNear(glow.radiance.x, (1.0 - PlatformMath::Exp(-1.0)) / sigma, 0.01));

    HeterogeneousVolumeReferenceMedium lit;
    lit.extinction = Vec3(0.01f, 0.01f, 0.01f);
    lit.albedo = Vec3(0.8f, 0.8f, 0.8f);
    lit.lightLuminance = Vec3(10.0f, 10.0f, 10.0f);
    lit.toLight = Vec3(0.0f, 0.0f, 1.0f);
    lit.shadowTransmittance = false;
    const HeterogeneousVolumeReferenceResult unshadowed = render::EvaluateHeterogeneousVolumeBox(
        rayOrigin, rayDirection, boundsOrigin, extent, lit, steps, 0.0f, shadow);
    const double scattering = 10.0 * 0.8 * sigma / (4.0 * math::Pi<double>)*sum;
    CHECK(VolumeNear(unshadowed.radiance.x, scattering, ReferenceTolerance));

    // 광선이 box 중심(z = 0)을 지나 광원 쪽 출구까지 50이다: 표본마다 exp(−σ × 1 × 50)을 곱한다.
    lit.shadowTransmittance = true;
    const HeterogeneousVolumeReferenceResult shadowed = render::EvaluateHeterogeneousVolumeBox(
        rayOrigin, rayDirection, boundsOrigin, extent, lit, steps, 0.0f, shadow);
    CHECK(VolumeNear(shadowed.radiance.x, scattering * PlatformMath::Exp(-sigma * 50.0),
                     ReferenceTolerance));

    HeterogeneousVolumeReferenceMedium opaque;
    opaque.extinction = Vec3(100.0f, 100.0f, 100.0f);
    opaque.emission = Vec3(1.0f, 1.0f, 1.0f);
    const HeterogeneousVolumeReferenceResult blocked = render::EvaluateHeterogeneousVolumeBox(
        rayOrigin, rayDirection, boundsOrigin, extent, opaque, steps, 0.0f, shadow);
    CHECK(blocked.steps == 1 && blocked.transmittance.x == 0.0f && blocked.radiance.x == 1.0f);

    const HeterogeneousVolumeReferenceResult missed =
        render::EvaluateHeterogeneousVolumeBox(Vec3(-100.0f, 80.0f, 0.0f), rayDirection,
                                               boundsOrigin, extent, emissive, steps, 0.0f, shadow);
    CHECK(missed.steps == 0 && missed.radiance.x == 0.0f && missed.transmittance.x == 1.0f);

    // jitter는 표본 위치만 민다(마지막 step이 남은 길이로 줄어 전체 구간은 같다).
    const HeterogeneousVolumeReferenceResult jittered = render::EvaluateHeterogeneousVolumeBox(
        rayOrigin, rayDirection, boundsOrigin, extent, emissive, steps, 0.5f, shadow);
    CHECK(VolumeNear(jittered.radiance.x, glow.radiance.x, 0.01));
}

// 자기 그림자 행진은 [0, 거리]와 box 교차를 step(그림자 step 계수)으로 나누고 마지막 step을 줄이지
// 않는다(UE RayMarchTransmittance): 구간 50을 step 1.5로 나누면 34 step = exp(−σ × 51)이다(해석식
// exp(−σ × 50)이 아니다). 광원까지 거리가 짧으면 그 거리에서 끊는다. box 밖 표본도 센다.
TEST(Renderer_HeterogeneousVolumeReferenceShadow) {
    const Vec3 boundsOrigin(0.0f, 0.0f, 0.0f);
    const Vec3 extent(50.0f, 50.0f, 50.0f);
    const Vec3 sigma(0.01f, 0.01f, 0.01f);
    render::HeterogeneousVolumeReferenceShadow shadow;
    shadow.resolution = IntVec3(100, 100, 100);
    shadow.stepFactor = 2.0f;
    const Vec3 even = render::HeterogeneousVolumeReferenceShadowTransmittance(
        Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), boundsOrigin, extent, sigma, shadow);
    CHECK(VolumeNear(even.x, PlatformMath::Exp(-0.01 * 50.0), ReferenceTolerance));

    shadow.stepFactor = 3.0f;
    const Vec3 uneven = render::HeterogeneousVolumeReferenceShadowTransmittance(
        Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), boundsOrigin, extent, sigma, shadow);
    CHECK(VolumeNear(uneven.x, PlatformMath::Exp(-0.01 * 51.0), ReferenceTolerance));

    shadow.distance = 20.0f;
    const Vec3 near = render::HeterogeneousVolumeReferenceShadowTransmittance(
        Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), boundsOrigin, extent, sigma, shadow);
    CHECK(VolumeNear(near.x, PlatformMath::Exp(-0.01 * 21.0), ReferenceTolerance));

    // box 밖 광원 쪽이면 1, 불투명이면 0이다.
    const Vec3 outside = render::HeterogeneousVolumeReferenceShadowTransmittance(
        Vec3(0.0f, 0.0f, 80.0f), Vec3(0.0f, 0.0f, 1.0f), boundsOrigin, extent, sigma, shadow);
    CHECK(outside.x == 1.0f && outside.y == 1.0f && outside.z == 1.0f);
    const Vec3 opaque = render::HeterogeneousVolumeReferenceShadowTransmittance(
        Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), boundsOrigin, extent,
        Vec3(100.0f, 100.0f, 100.0f), shadow);
    CHECK(opaque.x == 0.0f && opaque.y == 0.0f && opaque.z == 0.0f);
}

// 켜는 조건은 설정·show flag·Deferred·반사 capture 아님이다(UE
// ShouldRenderHeterogeneousVolumesForView).
TEST(Renderer_HeterogeneousVolumesWanted) {
    render::HeterogeneousVolumeSettings settings;
    render::RenderView view = MakeVolumeView();
    CHECK(!render::HeterogeneousVolumesWanted(settings, view, false));
    view.renderPath = render::RenderPath::Deferred;
    CHECK(render::HeterogeneousVolumesWanted(settings, view, false));
    CHECK(!render::HeterogeneousVolumesWanted(settings, view, true));
    // 경로 추적은 볼륨을 경로 안에서 적분한다(RayScene 13.8절).
    view.pathTraced = true;
    CHECK(!render::HeterogeneousVolumesWanted(settings, view, false));
    view.pathTraced = false;
    view.heterogeneousVolumes = false;
    CHECK(!render::HeterogeneousVolumesWanted(settings, view, false));
    view.heterogeneousVolumes = true;
    settings.enabled = false;
    CHECK(!render::HeterogeneousVolumesWanted(settings, view, false));

    render::ViewDesc desc = PerspectiveDesc();
    desc.heterogeneousVolumes = false;
    CHECK(!render::MakeRenderView(desc).Value().heterogeneousVolumes);
}

// local 광원은 감쇠 구와 bounds 구가 겹쳐야 하고, spot은 원뿔이 bounds 구에 닿아야 한다
// (UE AffectsBounds). directional은 늘 닿는다.
TEST(Renderer_HeterogeneousVolumeLightAffectsBounds) {
    const HeterogeneousVolumeBounds bounds{Vec3d(1000.0, 0.0, 0.0), Vec3d(10.0, 10.0, 10.0)};
    render::RenderLightDesc directional;
    directional.kind = render::RenderLightKind::Directional;
    CHECK(render::HeterogeneousVolumeLightAffectsBounds(directional, bounds));
    // 구 반경 √300 ≈ 17.3이다.
    CHECK(!render::HeterogeneousVolumeLightAffectsBounds(PointAt(Vec3d(), 980.0), bounds));
    CHECK(render::HeterogeneousVolumeLightAffectsBounds(PointAt(Vec3d(), 985.0), bounds));
    const Vec3d forward(1.0, 0.0, 0.0);
    CHECK(render::HeterogeneousVolumeLightAffectsBounds(SpotAt(Vec3d(), forward, 2000.0, 30.0),
                                                        bounds));
    CHECK(!render::HeterogeneousVolumeLightAffectsBounds(SpotAt(Vec3d(), -forward, 2000.0, 30.0),
                                                         bounds));
    CHECK(!render::HeterogeneousVolumeLightAffectsBounds(
        SpotAt(Vec3d(), Vec3d(0.0, 1.0, 0.0), 2000.0, 10.0), bounds));
    // 꼭짓점이 bounds 구 안이면 원뿔 방향과 무관하게 닿는다.
    CHECK(render::HeterogeneousVolumeLightAffectsBounds(
        SpotAt(Vec3d(1005.0, 0.0, 0.0), forward, 2000.0, 10.0), bounds));
}

// 광원 모음은 directional 순서 뒤 local 순서의 광원 데이터 번호이고, 종류 설정·채널·bounds로
// 거르며 local은 광원 데이터에 실린 수까지다. view 목록은 보이고 머티리얼이 있고 frustum 안인
// 볼륨을 거리 제곱 오름차순(같으면 행 순서)으로 놓는다.
TEST(Renderer_HeterogeneousVolumeViewGathersAndSorts) {
    SystemAllocator allocator;
    const render::RenderView view = MakeVolumeView();
    render::RenderLightTable lights(allocator);
    render::RenderLightDesc directional;
    directional.kind = render::RenderLightKind::Directional;
    directional.direction = Vec3d(0.0, 0.0, 1.0);
    render::RenderLightDesc rect = PointAt(Vec3d(1000.0, 0.0, 200.0), 500.0);
    rect.kind = render::RenderLightKind::Rect;
    rect.lightingChannels = 2;
    // rect 반 크기는 0.5 이상이어야 광원 테이블이 받는다(UE FRectLightSceneProxy 범위).
    rect.sourceRadius = 50.0f;
    rect.sourceLength = 50.0f;
    const render::RenderLightAdd lightAdds[] = {
        {LightId(0), directional},
        {LightId(1), PointAt(Vec3d(1000.0, 0.0, 200.0), 500.0)},
        {LightId(2), PointAt(Vec3d(5000.0, 0.0, 0.0), 500.0)},
        {LightId(3), rect}};
    SceneChangeList lightChanges;
    lightChanges.lightAdds = lightAdds;
    REQUIRE(lights.Reserve(lightChanges));
    lights.Apply(lightChanges);
    render::ViewLights visible(allocator);
    REQUIRE(lights.GatherViewLights(view, visible));
    REQUIRE(visible.directional.Size() == 1);
    // 광원 1의 광원 데이터 번호(directional 수 + local 순서)다.
    uint32 nearIndex = 0;
    for (uint32 index = 0; index < visible.local.Size(); ++index) {
        nearIndex = visible.local[index] == 1 ? 1 + index : nearIndex;
    }

    REQUIRE(nearIndex != 0);
    RenderHeterogeneousVolumeDesc volume = VolumeAt(Vec3d(1000.0, 0.0, 0.0));
    volume.localBoundsExtent = Vec3(10.0f, 10.0f, 10.0f);
    const HeterogeneousVolumeBounds bounds{Vec3d(1000.0, 0.0, 0.0), Vec3d(10.0, 10.0, 10.0)};
    render::HeterogeneousVolumeSettings settings;
    Array<uint32> gathered(allocator);
    REQUIRE(render::GatherHeterogeneousVolumeLights(lights, visible, 64, settings, volume, bounds,
                                                    gathered));
    CHECK(gathered.Size() == 2 && gathered[0] == 0 && gathered[1] == nearIndex);
    // 실린 local 수가 0이면 local은 없다.
    gathered.Clear();
    REQUIRE(render::GatherHeterogeneousVolumeLights(lights, visible, 0, settings, volume, bounds,
                                                    gathered));
    CHECK(gathered.Size() == 1 && gathered[0] == 0);
    // 종류 설정을 끄면 그 종류가 빠지고, 볼륨 채널 2면 rect만 채널이 겹친다.
    gathered.Clear();
    settings.lightTypeDirectional = false;
    REQUIRE(render::GatherHeterogeneousVolumeLights(lights, visible, 64, settings, volume, bounds,
                                                    gathered));
    CHECK(gathered.Size() == 1 && gathered[0] == nearIndex);
    gathered.Clear();
    settings.lightTypeDirectional = true;
    volume.lightingChannels = 2;
    REQUIRE(render::GatherHeterogeneousVolumeLights(lights, visible, 64, settings, volume, bounds,
                                                    gathered));
    CHECK(gathered.Size() == 1 && visible.local[gathered[0] - 1] == 3);

    // 행 0: 먼 볼륨, 1: 가까운 볼륨, 2: 카메라 뒤, 3: 숨김, 4: 머티리얼 없음, 5·6: 같은 거리.
    const render::RenderMaterialId material{SlotHandle{1, 1}};
    RenderHeterogeneousVolumeDesc descs[7] = {
        VolumeAt(Vec3d(3000.0, 0.0, 0.0)),   VolumeAt(Vec3d(1000.0, 0.0, 0.0)),
        VolumeAt(Vec3d(-2000.0, 0.0, 0.0)),  VolumeAt(Vec3d(1500.0, 0.0, 0.0)),
        VolumeAt(Vec3d(1500.0, 0.0, 0.0)),   VolumeAt(Vec3d(2000.0, 0.0, 100.0)),
        VolumeAt(Vec3d(2000.0, 0.0, -100.0))};
    for (RenderHeterogeneousVolumeDesc& desc : descs) {
        desc.localBoundsExtent = Vec3(10.0f, 10.0f, 10.0f);
        desc.material = material;
    }

    descs[3].visible = false;
    descs[4].material = render::RenderMaterialId{};
    RenderHeterogeneousVolumeAdd volumeAdds[7];
    for (uint32 index = 0; index < 7; ++index) {
        volumeAdds[index] = {VolumeId(index), descs[index]};
    }

    RenderHeterogeneousVolumeTable table(allocator);
    SceneChangeList volumeChanges;
    volumeChanges.heterogeneousVolumeAdds = volumeAdds;
    ApplyVolumes(table, volumeChanges);
    render::HeterogeneousVolumeView built(allocator);
    REQUIRE(render::BuildHeterogeneousVolumeView(table, lights, visible, 64, settings, view, true,
                                                 built));
    REQUIRE(built.volumes.Size() == 4);
    CHECK(built.volumes[0].row == 1 && built.volumes[1].row == 5 && built.volumes[2].row == 6 &&
          built.volumes[3].row == 0);
    CHECK(built.volumes[0].material.slot == material.slot);
    // directional은 모두를, 광원 1은 가까운 볼륨(행 1)만 비춘다.
    CHECK(built.volumes[0].lightOffset == 0 && built.volumes[0].lightCount == 2 &&
          built.lightIndices[1] == nearIndex);
    CHECK(built.volumes[1].lightOffset == 2 && built.volumes[1].lightCount == 1 &&
          built.volumes[3].lightOffset == 4 && built.lightIndices.Size() == 5);

    REQUIRE(render::BuildHeterogeneousVolumeView(table, lights, visible, 64, settings, view, false,
                                                 built));
    CHECK(built.volumes.IsEmpty() && built.lightIndices.IsEmpty());
}

// 추가·값 교체·제거와 계약 위반(이미 산 index, 해상도 0, 계수 0, NaN 행렬, 반 크기 0, 죽은 id)은
// 무시하고 세며 Error를 남긴다. 기본 desc는 UE 기본 계수다.
TEST(Renderer_HeterogeneousVolumeTableApplies) {
    VolumeCapturedErrors logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    RenderHeterogeneousVolumeTable table(allocator);
    const RenderHeterogeneousVolumeDesc defaults;
    CHECK(defaults.stepFactor == 1.0f && defaults.shadowStepFactor == 2.0f &&
          defaults.shadowBiasFactor == 0.5f && defaults.lightingDownsampleFactor == 2.0f &&
          defaults.voxelResolution == IntVec3(128, 128, 128) && defaults.visible &&
          defaults.material.IsNull() &&
          RenderHeterogeneousVolumeTable::ValidateDesc(defaults) == nullptr);

    const RenderHeterogeneousVolumeAdd adds[] = {{VolumeId(0), VolumeAt(Vec3d(100.0, 0.0, 0.0))},
                                                 {VolumeId(2), VolumeAt(Vec3d(200.0, 0.0, 0.0))}};
    SceneChangeList first;
    first.heterogeneousVolumeAdds = adds;
    ApplyVolumes(table, first);
    CHECK(table.LiveCount() == 2 && table.IsRowAlive(0) && !table.IsRowAlive(1) &&
          table.IsRowAlive(2));

    RenderHeterogeneousVolumeDesc noResolution = VolumeAt(Vec3d());
    noResolution.voxelResolution = IntVec3(0, 128, 128);
    RenderHeterogeneousVolumeDesc noStep = VolumeAt(Vec3d());
    noStep.stepFactor = 0.0f;
    RenderHeterogeneousVolumeDesc notFinite = VolumeAt(Vec3d());
    notFinite.localToWorld.At(0, 0) = platform::BitCast<double>(DoubleInfinityBits);
    RenderHeterogeneousVolumeDesc flat = VolumeAt(Vec3d());
    flat.localBoundsExtent = Vec3(64.0f, 0.0f, 64.0f);
    const RenderHeterogeneousVolumeAdd badAdds[] = {{VolumeId(0, 2), VolumeAt(Vec3d())},
                                                    {VolumeId(1), noResolution},
                                                    {VolumeId(3), noStep},
                                                    {VolumeId(4), notFinite},
                                                    {VolumeId(5), flat}};
    const RenderHeterogeneousVolumeUpdate updates[] = {
        {VolumeId(2), VolumeAt(Vec3d(300.0, 0.0, 0.0))}, {VolumeId(1), VolumeAt(Vec3d())}};
    const RenderHeterogeneousVolumeId removes[] = {VolumeId(0), VolumeId(6)};
    SceneChangeList second;
    second.heterogeneousVolumeAdds = badAdds;
    second.heterogeneousVolumeUpdates = updates;
    second.heterogeneousVolumeRemoves = removes;
    ApplyVolumes(table, second);
    // 제거가 먼저라 VolumeId(0, 2) 추가는 받아들여진다(새 generation).
    CHECK(table.LiveCount() == 2 && table.Find(VolumeId(0, 2)) != nullptr &&
          table.Find(VolumeId(0)) == nullptr);
    CHECK(table.Find(VolumeId(2))->localToWorld.m[12] == 300.0);
    CHECK(table.ContractViolations() == 6 && logs.Errors() == 6);
}

// 유효 캐시 방식은 Cinematic이면 값(0–2로 자름), 아니면 늘 in-scattering이다(UE
// GetLightingCacheMode).
TEST(Renderer_HeterogeneousVolumeLightingCacheMode) {
    using render::HeterogeneousVolumeLightingCache;
    render::HeterogeneousVolumeSettings settings;
    CHECK(render::HeterogeneousVolumeLightingCacheMode(settings) ==
          HeterogeneousVolumeLightingCache::Inscattering);
    const int32 values[] = {0, 1, 2};
    const HeterogeneousVolumeLightingCache cinematic[] = {
        HeterogeneousVolumeLightingCache::Off, HeterogeneousVolumeLightingCache::Transmittance,
        HeterogeneousVolumeLightingCache::Inscattering};
    for (int32 scalability = 0; scalability <= 3; ++scalability) {
        settings.scalability = scalability;
        for (int32 index = 0; index < 3; ++index) {
            settings.lightingCacheMode = values[index];
            const HeterogeneousVolumeLightingCache expected =
                scalability == 3 ? cinematic[index]
                                 : HeterogeneousVolumeLightingCache::Inscattering;
            CHECK(render::HeterogeneousVolumeLightingCacheMode(settings) == expected);
        }
    }

    settings.scalability = 3;
    settings.lightingCacheMode = 7;
    CHECK(render::HeterogeneousVolumeLightingCacheMode(settings) ==
          HeterogeneousVolumeLightingCache::Inscattering);
    settings.lightingCacheMode = -1;
    CHECK(render::HeterogeneousVolumeLightingCacheMode(settings) ==
          HeterogeneousVolumeLightingCache::Off);
}

// 캐시 해상도는 voxel 해상도 ÷ 계수(볼륨 값 또는 덮어쓰기, 0.125 하한)를 int로 내리고 x·y 1024, z
// 512로 자른다(UE GetLightingCacheResolution).
TEST(Renderer_HeterogeneousVolumeLightingCacheResolution) {
    render::HeterogeneousVolumeSettings settings;
    RenderHeterogeneousVolumeDesc desc;
    const IntVec3 halved = render::HeterogeneousVolumeLightingCacheResolution(desc, settings);
    CHECK(halved.x == 64 && halved.y == 64 && halved.z == 64);
    settings.lightingCacheDownsampleFactor = 4.0f;
    const IntVec3 quarter = render::HeterogeneousVolumeLightingCacheResolution(desc, settings);
    CHECK(quarter.x == 32 && quarter.y == 32 && quarter.z == 32);
    settings.lightingCacheDownsampleFactor = 0.01f;
    const IntVec3 capped = render::HeterogeneousVolumeLightingCacheResolution(desc, settings);
    CHECK(capped.x == 1024 && capped.y == 1024 && capped.z == 512);

    settings.lightingCacheDownsampleFactor = 0.0f;
    desc.lightingDownsampleFactor = 3.0f;
    desc.voxelResolution = IntVec3(2000, 10, 3);
    const IntVec3 truncated = render::HeterogeneousVolumeLightingCacheResolution(desc, settings);
    CHECK(truncated.x == 341 && truncated.y == 3 && truncated.z == 1);
    desc.lightingDownsampleFactor = 100.0f;
    desc.voxelResolution = IntVec3(16, 16, 16);
    const IntVec3 floor = render::HeterogeneousVolumeLightingCacheResolution(desc, settings);
    CHECK(floor.x == 1 && floor.y == 1 && floor.z == 1);
}

// 광원 경계 구: point는 (위치, 반경), spot은 원뿔 경계 구 두 갈래(UE ComputeBoundingSphereForCone),
// directional은 반경 0이다.
TEST(Renderer_HeterogeneousVolumeLightBoundingSphere) {
    const render::HeterogeneousVolumeLightSphere point =
        render::HeterogeneousVolumeLightBoundingSphere(PointAt(Vec3d(1.0, 2.0, 3.0), 100.0));
    CHECK(point.center.x == 1.0 && point.center.y == 2.0 && point.center.z == 3.0 &&
          point.radius == 100.0);

    // 바깥 60°(cos 0.5 < cos 45°): 중심 = 위치 + 축 × r cos, 반경 = r sin이다.
    const render::HeterogeneousVolumeLightSphere wide =
        render::HeterogeneousVolumeLightBoundingSphere(
            SpotAt(Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0), 100.0, 60.0));
    CHECK(VolumeNear(wide.center.x, 50.0, 1.0e-5) &&
          VolumeNear(wide.radius, 100.0 * 0.8660254, 1.0e-5));

    // 바깥 30°: 반경 = r ÷ (2 cos), 중심 = 위치 + 축 × 반경이다.
    const render::HeterogeneousVolumeLightSphere narrow =
        render::HeterogeneousVolumeLightBoundingSphere(
            SpotAt(Vec3d(0.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), 100.0, 30.0));
    const double radius = 100.0 / (2.0 * 0.8660254);
    CHECK(VolumeNear(narrow.radius, radius, 1.0e-5) &&
          VolumeNear(narrow.center.y, radius, 1.0e-5) && math::Abs(narrow.center.x) < 1.0e-9);

    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    CHECK(render::HeterogeneousVolumeLightBoundingSphere(sun).radius == 0.0);
}

// voxel 범위: 광원 구를 instance 공간 UV로 바꿔 floor·ceil로 자르고, directional·culling 끔은 전
// 범위다. 한 축이 voxel 하나면 dispatch하지 않는다(UE :965–1013).
TEST(Renderer_HeterogeneousVolumeLightingCacheVoxelRange) {
    RenderHeterogeneousVolumeDesc desc;
    const IntVec3 size(64, 64, 64);
    const render::HeterogeneousVolumeVoxelRange inside =
        render::HeterogeneousVolumeLightingCacheVoxelRange(PointAt(Vec3d(0.0, 0.0, 0.0), 10.0),
                                                           desc, size, true);
    CHECK(inside.min.x == 27 && inside.min.y == 27 && inside.min.z == 27);
    CHECK(inside.max.x == 37 && inside.max.y == 37 && inside.max.z == 37);
    CHECK(render::HeterogeneousVolumeLightingCacheDispatches(inside));

    const render::HeterogeneousVolumeVoxelRange outside =
        render::HeterogeneousVolumeLightingCacheVoxelRange(PointAt(Vec3d(500.0, 0.0, 0.0), 10.0),
                                                           desc, size, true);
    CHECK(outside.min.x == 63 && outside.max.x == 63);
    CHECK(!render::HeterogeneousVolumeLightingCacheDispatches(outside));

    const render::HeterogeneousVolumeVoxelRange unculled =
        render::HeterogeneousVolumeLightingCacheVoxelRange(PointAt(Vec3d(500.0, 0.0, 0.0), 10.0),
                                                           desc, size, false);
    CHECK(unculled.min.x == 0 && unculled.max.x == 63 && unculled.max.z == 63);
    render::RenderLightDesc sun;
    sun.kind = render::RenderLightKind::Directional;
    const render::HeterogeneousVolumeVoxelRange directional =
        render::HeterogeneousVolumeLightingCacheVoxelRange(sun, desc, size, true);
    CHECK(directional.min.y == 0 && directional.max.y == 63);

    // world 배율 2: instance 반 크기 = 반경 × 0.5(UE GetScaleVector)다.
    desc.localToWorld = Mat4d::Scale(Vec3d(2.0, 2.0, 2.0));
    const render::HeterogeneousVolumeVoxelRange scaled =
        render::HeterogeneousVolumeLightingCacheVoxelRange(PointAt(Vec3d(0.0, 0.0, 0.0), 10.0),
                                                           desc, size, true);
    CHECK(scaled.min.x == 29 && scaled.max.x == 35);

    // 한 축 해상도 1이면 그 축 max − min = 0이다.
    const render::HeterogeneousVolumeVoxelRange flat =
        render::HeterogeneousVolumeLightingCacheVoxelRange(sun, desc, IntVec3(64, 64, 1), true);
    CHECK(flat.max.z == 0 && !render::HeterogeneousVolumeLightingCacheDispatches(flat));
}

// 그림자 bias = |instance → world voxel 벡터| × shadowBiasFactor, 해상도 0이면 0이다(UE
// CalcShadowBias).
TEST(Renderer_HeterogeneousVolumeShadowBias) {
    RenderHeterogeneousVolumeDesc desc;
    const double root3 = math::Sqrt(3.0);
    CHECK(VolumeNear(render::HeterogeneousVolumeShadowBias(desc, IntVec3(64, 64, 64)), root3,
                     1.0e-6));
    CHECK(render::HeterogeneousVolumeShadowBias(desc, IntVec3(0, 0, 0)) == 0.0f);
    desc.localToWorld = Mat4d::Scale(Vec3d(2.0, 2.0, 2.0));
    CHECK(VolumeNear(render::HeterogeneousVolumeShadowBias(desc, IntVec3(64, 64, 64)), 2.0 * root3,
                     1.0e-6));
}

// CPU 참조 캐시: 그림자 없으면 voxel 값 = 광원 휘도(방식 2 적분 = 방식 0), 삼선형은 가장자리를
// 자르고, bias 0·옅은 매질이면 방식 2·1 적분이 방식 0과 상대 1e−2 안이다.
TEST(Renderer_HeterogeneousVolumeReferenceCache) {
    using render::HeterogeneousVolumeLightingCache;
    const Vec3 boundsOrigin(0.0f, 0.0f, 0.0f);
    const Vec3 extent(50.0f, 50.0f, 50.0f);
    HeterogeneousVolumeReferenceMedium medium;
    medium.extinction = Vec3(0.001f, 0.001f, 0.001f);
    medium.albedo = Vec3(0.5f, 0.5f, 0.5f);
    medium.lightLuminance = Vec3(2.0f, 2.0f, 2.0f);
    medium.toLight = Vec3(0.0f, 0.0f, 1.0f);
    medium.shadowTransmittance = false;
    render::HeterogeneousVolumeReferenceShadow shadow;
    shadow.resolution = IntVec3(16, 16, 16);
    render::HeterogeneousVolumeReferenceCache cache;
    cache.mode = HeterogeneousVolumeLightingCache::Inscattering;
    cache.resolution = IntVec3(16, 16, 16);
    cache.voxelBias = 0.0f;
    const Vec3 lit = render::HeterogeneousVolumeReferenceCacheVoxel(IntVec3(3, 4, 5), boundsOrigin,
                                                                    extent, medium, shadow, cache);
    CHECK(lit.x == 2.0f && lit.y == 2.0f && lit.z == 2.0f);

    const Vec3 origin(-100.0f, 0.0f, 0.0f);
    const Vec3 direction(1.0f, 0.0f, 0.0f);
    const HeterogeneousVolumeHit hit =
        render::IntersectHeterogeneousVolumeBox(origin, direction, boundsOrigin, extent);
    const float step =
        render::HeterogeneousVolumeStepSize(direction, -1.0f, 1.0f, extent, shadow.resolution);
    const HeterogeneousVolumeSteps steps =
        render::HeterogeneousVolumeStepCount(hit.tMin, hit.tMax, step, extent, 512);
    const HeterogeneousVolumeReferenceResult direct = render::EvaluateHeterogeneousVolumeBox(
        origin, direction, boundsOrigin, extent, medium, steps, 0.0f, shadow);
    const HeterogeneousVolumeReferenceResult cached = render::EvaluateHeterogeneousVolumeBox(
        origin, direction, boundsOrigin, extent, medium, steps, 0.0f, shadow, cache);
    CHECK(VolumeNear(cached.radiance.x, direct.radiance.x, 1.0e-5));

    // 그림자 행진 투과율 캐시: uvw z 0은 voxel 0 그대로다(가장자리 clamp).
    medium.shadowTransmittance = true;
    cache.mode = HeterogeneousVolumeLightingCache::Transmittance;
    const Vec3 edge = render::SampleHeterogeneousVolumeReferenceCache(
        Vec3(0.5f, 0.5f, 0.0f), boundsOrigin, extent, medium, shadow, cache);
    const Vec3 low = render::HeterogeneousVolumeReferenceCacheVoxel(IntVec3(7, 7, 0), boundsOrigin,
                                                                    extent, medium, shadow, cache);
    const Vec3 high = render::HeterogeneousVolumeReferenceCacheVoxel(IntVec3(8, 8, 0), boundsOrigin,
                                                                     extent, medium, shadow, cache);
    CHECK(VolumeNear(edge.x, 0.5 * (low.x + high.x), 1.0e-6) && low.x < 1.0f);

    const HeterogeneousVolumeReferenceResult shadowed = render::EvaluateHeterogeneousVolumeBox(
        origin, direction, boundsOrigin, extent, medium, steps, 0.0f, shadow);
    const HeterogeneousVolumeReferenceResult transmittanceCached =
        render::EvaluateHeterogeneousVolumeBox(origin, direction, boundsOrigin, extent, medium,
                                               steps, 0.0f, shadow, cache);
    CHECK(VolumeNear(transmittanceCached.radiance.x, shadowed.radiance.x, 1.0e-2));
    cache.mode = HeterogeneousVolumeLightingCache::Inscattering;
    const HeterogeneousVolumeReferenceResult inscatteringCached =
        render::EvaluateHeterogeneousVolumeBox(origin, direction, boundsOrigin, extent, medium,
                                               steps, 0.0f, shadow, cache);
    CHECK(VolumeNear(inscatteringCached.radiance.x, shadowed.radiance.x, 1.0e-2));

    // 빈 매질: 방식 2는 0, 방식 1은 1이다.
    medium.extinction = Vec3(0.0f, 0.0f, 0.0f);
    CHECK(render::HeterogeneousVolumeReferenceCacheVoxel(IntVec3(0, 0, 0), boundsOrigin, extent,
                                                         medium, shadow, cache)
              .x == 0.0f);
    cache.mode = HeterogeneousVolumeLightingCache::Transmittance;
    CHECK(render::HeterogeneousVolumeReferenceCacheVoxel(IntVec3(0, 0, 0), boundsOrigin, extent,
                                                         medium, shadow, cache)
              .x == 1.0f);
}

// 설정 기본값은 UE와 같고(show flag 켬), allowed 0이면 켬과 무관하게 끈다.
TEST(Renderer_HeterogeneousVolumeSettingsFromCVars) {
    CHECK(render::ViewDesc{}.heterogeneousVolumes);
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const render::HeterogeneousVolumeSettings volume =
            render::HeterogeneousVolumeSettingsFromCVars();
        CHECK(volume.enabled && volume.maxStepCount == 512 && volume.stepSize == -1.0f &&
              volume.shadowStepSize == -1.0f);
        CHECK(volume.maxTraceDistance == 30000.0f && volume.maxShadowTraceDistance == 30000.0f &&
              volume.jitter);
        CHECK(volume.lightTypeDirectional && volume.lightTypePoint && volume.lightTypeSpot &&
              volume.lightTypeRect);
        CHECK(volume.scalability == 3 && volume.lightingCacheMode == 2 &&
              volume.lightingCacheDownsampleFactor == 0.0f && volume.lightingCacheBoundsCulling);
        CHECK(volume.heightFog && volume.volumetricFog && volume.fogInscatteringMode == 2 &&
              volume.depthSort && volume.continuousLod && volume.continuousLodBias == 0.0f);
        CHECK(volume.downsampleFactor == 1.0f && volume.upsampleMode == 2 &&
              volume.filterMode == 2 && volume.filterWidth == 3 && !volume.velocity &&
              volume.stochasticFiltering == 3);
        CHECK(volume.indirectLighting == 0.0f && volume.indirectLightingMode == 0 &&
              !volume.ambientOcclusion && volume.ambientOcclusionDownsampleFactor == 4.0f &&
              volume.ambientOcclusionRayCountX == 4 && volume.ambientOcclusionRayCountY == 4 &&
              volume.ambientOcclusionMaxTraceDistance == 1000.0f &&
              volume.ambientOcclusionMaxStepCount == 64);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const assignments[][2] = {
        {"render.heterogeneous_volumes.allowed", "0"},
        {"render.heterogeneous_volumes.max_step_count", "64"},
        {"render.heterogeneous_volumes.step_size", "2"},
        {"render.heterogeneous_volumes.shadow_step_size", "4"},
        {"render.heterogeneous_volumes.max_trace_distance", "1000"},
        {"render.heterogeneous_volumes.max_shadow_trace_distance", "500"},
        {"render.heterogeneous_volumes.jitter", "0"},
        {"render.heterogeneous_volumes.light_type.rect", "0"},
        {"render.heterogeneous_volumes.scalability", "2"},
        {"render.heterogeneous_volumes.lighting_cache", "1"},
        {"render.heterogeneous_volumes.lighting_cache.downsample_factor", "4"},
        {"render.heterogeneous_volumes.lighting_cache.bounds_culling", "0"},
        {"render.heterogeneous_volumes.height_fog", "0"},
        {"render.heterogeneous_volumes.volumetric_fog", "0"},
        {"render.heterogeneous_volumes.apply_fog_inscattering", "1"},
        {"render.heterogeneous_volumes.depth_sort", "0"},
        {"render.heterogeneous_volumes.clod", "0"},
        {"render.heterogeneous_volumes.clod.bias", "1.5"},
        {"render.heterogeneous_volumes.downsample_factor", "2"},
        {"render.heterogeneous_volumes.upsample", "1"},
        {"render.heterogeneous_volumes.filter", "3"},
        {"render.heterogeneous_volumes.filter.width", "5"},
        {"render.heterogeneous_volumes.velocity", "1"},
        {"render.heterogeneous_volumes.stochastic_filtering", "1"},
        {"render.heterogeneous_volumes.indirect_lighting", "1.5"},
        {"render.heterogeneous_volumes.indirect_lighting.mode", "2"},
        {"render.heterogeneous_volumes.ambient_occlusion", "1"},
        {"render.heterogeneous_volumes.ambient_occlusion.downsample_factor", "2"},
        {"render.heterogeneous_volumes.ambient_occlusion.ray_count.x", "3"},
        {"render.heterogeneous_volumes.ambient_occlusion.ray_count.y", "5"},
        {"render.heterogeneous_volumes.ambient_occlusion.max_trace_distance", "250"},
        {"render.heterogeneous_volumes.ambient_occlusion.max_step_count", "16"}};
    for (const auto& assignment : assignments) {
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                      assignment[1]));
    }

    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const render::HeterogeneousVolumeSettings volume =
        render::HeterogeneousVolumeSettingsFromCVars();
    CHECK(!volume.enabled && volume.maxStepCount == 64 && volume.stepSize == 2.0f &&
          volume.shadowStepSize == 4.0f);
    CHECK(volume.maxTraceDistance == 1000.0f && volume.maxShadowTraceDistance == 500.0f &&
          !volume.jitter && !volume.lightTypeRect && volume.lightTypeSpot);
    CHECK(volume.scalability == 2 && volume.lightingCacheMode == 1 &&
          volume.lightingCacheDownsampleFactor == 4.0f && !volume.lightingCacheBoundsCulling);
    CHECK(!volume.heightFog && !volume.volumetricFog && volume.fogInscatteringMode == 1 &&
          !volume.depthSort && !volume.continuousLod && volume.continuousLodBias == 1.5f);
    CHECK(volume.downsampleFactor == 2.0f && volume.upsampleMode == 1 && volume.filterMode == 3 &&
          volume.filterWidth == 5 && volume.velocity && volume.stochasticFiltering == 1);
    CHECK(volume.indirectLighting == 1.5f && volume.indirectLightingMode == 2 &&
          volume.ambientOcclusion && volume.ambientOcclusionDownsampleFactor == 2.0f &&
          volume.ambientOcclusionRayCountX == 3 && volume.ambientOcclusionRayCountY == 5 &&
          volume.ambientOcclusionMaxTraceDistance == 250.0f &&
          volume.ambientOcclusionMaxStepCount == 16);
}

// 간접광의 유효 방식이다(47.5h절 HV4): 배율 0·Low·High는 끔, Epic은 조명 캐시, Cinematic은
// 설정값이다.
TEST(Renderer_HeterogeneousVolumeIndirectLightingMode) {
    using Mode = render::HeterogeneousVolumeIndirectLighting;
    render::HeterogeneousVolumeSettings settings;
    settings.indirectLightingMode = 2;
    CHECK(render::HeterogeneousVolumeIndirectLightingMode(settings) == Mode::Off);
    settings.indirectLighting = 1.0f;
    CHECK(render::HeterogeneousVolumeIndirectLightingMode(settings) == Mode::SingleScattering);
    settings.indirectLightingMode = 1;
    CHECK(render::HeterogeneousVolumeIndirectLightingMode(settings) == Mode::LightingCache);
    settings.indirectLightingMode = 0;
    CHECK(render::HeterogeneousVolumeIndirectLightingMode(settings) == Mode::Off);
    settings.scalability = 2;
    CHECK(render::HeterogeneousVolumeIndirectLightingMode(settings) == Mode::LightingCache);
    settings.indirectLightingMode = 2;
    settings.scalability = 1;
    CHECK(render::HeterogeneousVolumeIndirectLightingMode(settings) == Mode::Off);
}

// 가림 볼륨의 해상도와 광선의 상한이다(47.5h절 HV4).
TEST(Renderer_HeterogeneousVolumeAmbientOcclusionShape) {
    render::RenderHeterogeneousVolumeDesc desc;
    desc.voxelResolution = IntVec3(128, 64, 6);
    render::HeterogeneousVolumeSettings settings;
    const auto sizeAt = [&](float lod) noexcept {
        return render::HeterogeneousVolumeAmbientOcclusionResolution(desc, settings, lod);
    };
    CHECK((sizeAt(0.0f) == IntVec3(32, 16, 1)));
    CHECK((sizeAt(1.0f) == IntVec3(16, 8, 1)));
    settings.ambientOcclusionDownsampleFactor = 0.0f;
    desc.voxelResolution = IntVec3(200, 16, 100);
    CHECK((sizeAt(0.0f) == IntVec3(1024, 128, 512)));
    settings.ambientOcclusionDownsampleFactor = 1000.0f;
    CHECK((sizeAt(0.0f) == IntVec3(6, 1, 3)));

    settings.ambientOcclusionRayCountX = 0;
    settings.ambientOcclusionRayCountY = 100;
    settings.ambientOcclusionMaxTraceDistance = 1000.0f;
    settings.maxShadowTraceDistance = 300.0f;
    settings.ambientOcclusionMaxStepCount = 64;
    settings.maxStepCount = 20;
    const render::HeterogeneousVolumeAmbientOcclusionRays rays =
        render::HeterogeneousVolumeAmbientOcclusionRaysOf(settings);
    CHECK((rays.count == IntVec2(1, 8)));
    CHECK(rays.distance == 300.0f && rays.maxStepCount == 20);
}

// CPU 참조의 간접광과 가림이다(47.5h절 HV4). 고른 빛 L 속의 흩뿌리기만 하는 매질은 L × (1 − T)를
// 내고, 가림은 가운데가 가장 크다.
TEST(Renderer_HeterogeneousVolumeReferenceIndirect) {
    const Vec3 center(0.0f, 0.0f, 0.0f);
    const Vec3 extent(8.0f, 8.0f, 8.0f);
    render::HeterogeneousVolumeReferenceMedium medium;
    medium.extinction = Vec3(0.05f, 0.05f, 0.05f);
    medium.albedo = Vec3(1.0f, 1.0f, 1.0f);
    medium.indirect = Vec3(0.5f, 1.0f, 2.0f);
    const Vec3 start(-20.0f, 0.0f, 0.0f);
    const Vec3 along(1.0f, 0.0f, 0.0f);
    render::HeterogeneousVolumeSteps steps;
    steps.count = 256;
    steps.stepSize = 16.0f / 256.0f;
    const render::HeterogeneousVolumeReferenceResult result =
        render::EvaluateHeterogeneousVolumeBox(start, along, center, extent, medium, steps, 0.5f,
                                               render::HeterogeneousVolumeReferenceShadow{});
    const float covered = 1.0f - result.transmittance.x;
    CHECK(covered > 0.5f && covered < 0.6f);
    CHECK(math::Abs(result.radiance.x - 0.5f * covered) < 0.01f);
    CHECK(math::Abs(result.radiance.y - covered) < 0.01f);
    CHECK(math::Abs(result.radiance.z - 2.0f * covered) < 0.02f);

    render::HeterogeneousVolumeAmbientOcclusionRays rays;
    rays.count = IntVec2(4, 4);
    rays.distance = 1000.0f;
    rays.maxStepCount = 64;
    const render::HeterogeneousVolumeReferenceShadow shadow;
    const auto openAt = [&](const Vec3& position, float extinction) noexcept {
        return render::HeterogeneousVolumeReferenceAmbientOcclusion(
            position, center, extent, Vec3(extinction, extinction, extinction), shadow, rays);
    };
    CHECK(math::Abs(openAt(center, 0.0f) - 1.0f) < 1.0e-6f);
    CHECK(openAt(center, 100.0f) < 1.0e-6f);
    const float middle = openAt(center, 0.05f);
    // 가운데에서 벽까지는 8보다 멀고 꼭짓점까지보다 가깝다.
    CHECK(middle < 0.671f && middle > 0.499f);
    CHECK(openAt(Vec3(7.5f, 7.5f, 7.5f), 0.05f) > middle + 0.05f);
    // 짧은 광선은 덜 가린다.
    rays.distance = 1.0f;
    CHECK(openAt(center, 0.05f) > 0.9f);
}

// 안개 방식은 Cinematic이면 clamp(값, 0, 2), 아니면 선형 근사다. 축소 배율은 int(clamp(값, 1, 8)),
// 축소 크기는 올림이다. 업샘플 계획은 f mod 3 = 0이면 3, 아니면 2로 나누고 나누어떨어지지
// 않으면(5·7) 멈춘다. velocity·오프라인 렌더는 Cinematic만이다(47.5d절 HV5).
TEST(Renderer_HeterogeneousVolumeFogAndDownsample) {
    using render::HeterogeneousVolumeFogInscattering;
    render::HeterogeneousVolumeSettings settings;
    CHECK(render::HeterogeneousVolumeFogInscatteringMode(settings) ==
          HeterogeneousVolumeFogInscattering::LinearApproximation);
    settings.fogInscatteringMode = 1;
    CHECK(render::HeterogeneousVolumeFogInscatteringMode(settings) ==
          HeterogeneousVolumeFogInscattering::Reference);
    settings.fogInscatteringMode = 0;
    CHECK(render::HeterogeneousVolumeFogInscatteringMode(settings) ==
          HeterogeneousVolumeFogInscattering::Off);
    settings.fogInscatteringMode = 7;
    CHECK(render::HeterogeneousVolumeFogInscatteringMode(settings) ==
          HeterogeneousVolumeFogInscattering::LinearApproximation);
    settings.fogInscatteringMode = 0;
    settings.scalability = 2;
    CHECK(render::HeterogeneousVolumeFogInscatteringMode(settings) ==
          HeterogeneousVolumeFogInscattering::LinearApproximation);

    const float factors[] = {0.5f, 1.0f, 1.9f, 8.0f, 9.0f};
    const int32 expected[] = {1, 1, 1, 8, 8};
    for (uint32 index = 0; index < 5; ++index) {
        settings.downsampleFactor = factors[index];
        CHECK(render::HeterogeneousVolumeDownsampleFactor(settings) == expected[index]);
    }

    settings.downsampleFactor = PlatformMath::QuietNaN<float>();
    CHECK(render::HeterogeneousVolumeDownsampleFactor(settings) == 1);
    const IntVec2 scaled = render::HeterogeneousVolumeDownsampledSize(IntVec2(1281, 720), 2);
    CHECK(scaled.x == 641 && scaled.y == 360);
    const IntVec2 same = render::HeterogeneousVolumeDownsampledSize(IntVec2(1281, 720), 0);
    CHECK(same.x == 1281 && same.y == 720);

    const auto plan = [](int32 factor, int32 mode) noexcept {
        return render::HeterogeneousVolumeUpsampleSteps(factor, mode);
    };
    const auto two = plan(2, 2);
    CHECK(two.stepCount == 1 && two.steps[0] == 2 && two.residualFactor == 1);
    const auto three = plan(3, 1);
    CHECK(three.stepCount == 1 && three.steps[0] == 3 && three.residualFactor == 1);
    const auto four = plan(4, 2);
    CHECK(four.stepCount == 2 && four.steps[0] == 2 && four.steps[1] == 2 &&
          four.residualFactor == 1);
    const auto six = plan(6, 2);
    CHECK(six.stepCount == 2 && six.steps[0] == 3 && six.steps[1] == 2 && six.residualFactor == 1);
    const auto eight = plan(8, 2);
    CHECK(eight.stepCount == 3 && eight.steps[2] == 2 && eight.residualFactor == 1);
    CHECK(plan(5, 2).stepCount == 0 && plan(5, 2).residualFactor == 5);
    CHECK(plan(7, 2).stepCount == 0 && plan(7, 2).residualFactor == 7);
    CHECK(plan(4, 0).stepCount == 0 && plan(4, 0).residualFactor == 4);
    CHECK(plan(1, 2).stepCount == 0 && plan(1, 2).residualFactor == 1);

    settings.upsampleMode = 5;
    settings.filterMode = -1;
    settings.filterWidth = 40;
    CHECK(render::HeterogeneousVolumeUpsampleMode(settings) == 2 &&
          render::HeterogeneousVolumeFilterMode(settings) == 0 &&
          render::HeterogeneousVolumeFilterWidth(settings) == 11);

    render::HeterogeneousVolumeSettings cinematic;
    CHECK(!render::HeterogeneousVolumeWritesVelocity(cinematic));
    cinematic.velocity = true;
    CHECK(render::HeterogeneousVolumeWritesVelocity(cinematic));
    render::ViewDesc offlineDesc = PerspectiveDesc();
    CHECK(!offlineDesc.offlineRender);
    offlineDesc.offlineRender = true;
    const render::RenderView offlineView = render::MakeRenderView(offlineDesc).Value();
    CHECK(offlineView.offlineRender &&
          render::HeterogeneousVolumeOfflineRender(cinematic, offlineView));
    CHECK(!render::HeterogeneousVolumeOfflineRender(cinematic, MakeVolumeView()));
    cinematic.scalability = 2;
    CHECK(!render::HeterogeneousVolumeWritesVelocity(cinematic) &&
          !render::HeterogeneousVolumeOfflineRender(cinematic, offlineView));
}

// holdout은 alpha 전파 ∧ 볼륨 holdout이다. 구 반경은 min(열 길이 최대 × |local 반 크기|, |world 반
// 크기|)다(UE FBoxSphereBounds::TransformBy).
TEST(Renderer_HeterogeneousVolumeHoldoutAndSphereRadius) {
    RenderHeterogeneousVolumeDesc volume;
    CHECK(!render::HeterogeneousVolumeIsHoldout(volume, true));
    volume.holdout = true;
    CHECK(render::HeterogeneousVolumeIsHoldout(volume, true) &&
          !render::HeterogeneousVolumeIsHoldout(volume, false));

    const HeterogeneousVolumeBounds local =
        render::HeterogeneousVolumeLocalBounds(IntVec3(128, 64, 32), true);
    const double localLength = PlatformMath::Sqrt(64.0 * 64.0 + 32.0 * 32.0 + 16.0 * 16.0);
    const HeterogeneousVolumeBounds same =
        render::HeterogeneousVolumeWorldBounds(local, Mat4d::Identity(), Mat4d::Identity());
    CHECK(VolumeNear(same.sphereRadius, localLength, 1.0e-12));
    // 45° 회전은 world 반 크기가 커지고 열 길이는 1이라 local 반경이 작다.
    const HeterogeneousVolumeBounds turned = render::HeterogeneousVolumeWorldBounds(
        local, Mat4d::Identity(),
        Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::HalfPi<double> * 0.5).ToMatrix());
    CHECK(VolumeNear(turned.sphereRadius, localLength, 1.0e-9) &&
          turned.extent.Length() > localLength);
    // 비균일 scale (2, 1, 1)은 열 길이 2 × local 반경보다 world 반 크기 길이가 작다.
    const HeterogeneousVolumeBounds stretched = render::HeterogeneousVolumeWorldBounds(
        local, Mat4d::Scale(Vec3d(2.0, 1.0, 1.0)), Mat4d::Identity());
    const double stretchedLength = PlatformMath::Sqrt(128.0 * 128.0 + 32.0 * 32.0 + 16.0 * 16.0);
    CHECK(stretchedLength < 2.0 * localLength &&
          VolumeNear(stretched.sphereRadius, stretchedLength, 1.0e-9));
}

// CLOD는 끄면 0, frustum 밖이면 MaxLOD(floor(log2 최소 해상도)), 안이면 log2(최소 해상도 ÷ 덮는
// 픽셀)을 [0, MaxLOD]로 자르고 멀수록 커진다. 축소 배율 2는 LOD를 1 올린다. bias는 MaxLOD − LOD로
// 잘리고 계수는 2^(LOD + bias)다. 캐시 해상도는 2^LOD를 곱한 계수로 나눈다(UE
// CalcLOD·CalcLODFactor).
TEST(Renderer_HeterogeneousVolumeContinuousLod) {
    const render::RenderView view = MakeVolumeView();
    render::HeterogeneousVolumeSettings settings;
    RenderHeterogeneousVolumeDesc volume;
    const auto boundsAt = [](double x) noexcept {
        return HeterogeneousVolumeBounds{Vec3d(x, 0.0, 0.0), Vec3d(64.0, 64.0, 64.0),
                                         PlatformMath::Sqrt(3.0) * 64.0};
    };
    const auto lodAt = [&](double x, int32 factor) noexcept {
        return render::HeterogeneousVolumeContinuousLod(settings, view, volume, boundsAt(x),
                                                        factor);
    };

    CHECK(lodAt(100.0, 1).lod == 0.0f && lodAt(-5000.0, 1).lod == 7.0f &&
          lodAt(100000.0, 1).lod == 7.0f);
    // 거리 = 중심 거리 − 반경, 픽셀 폭 = tan 45° ÷ 640, 덮는 픽셀 = 128 ÷ (거리 × 픽셀 폭)이다.
    const double distance = 10000.0 - PlatformMath::Sqrt(3.0) * 64.0;
    const double coverage = 128.0 / (distance / 640.0);
    const double expectedLod = PlatformMath::Log2(128.0 / coverage);
    CHECK(VolumeNear(lodAt(10000.0, 1).lod, expectedLod, 1.0e-5));
    CHECK(lodAt(5000.0, 1).lod < lodAt(10000.0, 1).lod &&
          lodAt(10000.0, 1).lod < lodAt(20000.0, 1).lod);
    CHECK(VolumeNear(lodAt(10000.0, 2).lod, expectedLod + 1.0, 1.0e-5));

    settings.continuousLodBias = 10.0f;
    const render::HeterogeneousVolumeLod biased = lodAt(10000.0, 1);
    CHECK(VolumeNear(biased.bias, 7.0 - biased.lod, 1.0e-6));
    settings.continuousLodBias = -2.0f;
    CHECK(lodAt(10000.0, 1).bias == -2.0f);
    settings.continuousLod = false;
    CHECK(lodAt(10000.0, 1).lod == 0.0f && lodAt(10000.0, 1).bias == 0.0f);

    CHECK(render::HeterogeneousVolumeLodFactor(3.0f, 1.0f) == 16.0f &&
          render::HeterogeneousVolumeLodFactor(0.0f, 0.0f) == 1.0f);
    const IntVec3 cache =
        render::HeterogeneousVolumeLightingCacheResolution(volume, settings, 1.0f);
    CHECK(cache.x == 32 && cache.y == 32 && cache.z == 32);
    // 덮어쓰기 계수는 LOD를 곱하지 않는다.
    settings.lightingCacheDownsampleFactor = 4.0f;
    const IntVec3 overridden =
        render::HeterogeneousVolumeLightingCacheResolution(volume, settings, 2.0f);
    CHECK(overridden.x == 32 && overridden.y == 32 && overridden.z == 32);
}

// 깊이 정렬을 끄면 view 목록이 장면 테이블 행 순서다(UE .DepthSort 0).
TEST(Renderer_HeterogeneousVolumeDepthSortOff) {
    SystemAllocator allocator;
    const render::RenderView view = MakeVolumeView();
    render::RenderLightTable lights(allocator);
    render::ViewLights visible(allocator);
    REQUIRE(lights.GatherViewLights(view, visible));
    const render::RenderMaterialId material{SlotHandle{1, 1}};
    RenderHeterogeneousVolumeDesc descs[2] = {VolumeAt(Vec3d(3000.0, 0.0, 0.0)),
                                              VolumeAt(Vec3d(1000.0, 0.0, 0.0))};
    RenderHeterogeneousVolumeAdd adds[2];
    for (uint32 index = 0; index < 2; ++index) {
        descs[index].localBoundsExtent = Vec3(10.0f, 10.0f, 10.0f);
        descs[index].material = material;
        adds[index] = {VolumeId(index), descs[index]};
    }

    RenderHeterogeneousVolumeTable table(allocator);
    SceneChangeList changes;
    changes.heterogeneousVolumeAdds = adds;
    ApplyVolumes(table, changes);
    render::HeterogeneousVolumeSettings settings;
    render::HeterogeneousVolumeView built(allocator);
    REQUIRE(render::BuildHeterogeneousVolumeView(table, lights, visible, 64, settings, view, true,
                                                 built));
    REQUIRE(built.volumes.Size() == 2);
    CHECK(built.volumes[0].row == 1 && built.volumes[1].row == 0);
    settings.depthSort = false;
    REQUIRE(render::BuildHeterogeneousVolumeView(table, lights, visible, 64, settings, view, true,
                                                 built));
    REQUIRE(built.volumes.Size() == 2);
    CHECK(built.volumes[0].row == 0 && built.volumes[1].row == 1);
}

} // namespace rocks::test
