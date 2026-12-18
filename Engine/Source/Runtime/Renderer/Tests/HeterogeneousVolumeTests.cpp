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
// 그림자 행진, 켜는 조건, 광원 bounds 판정·모음, view 목록 정렬.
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
class ErrorCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        errors += event.level == LogLevel::Error ? 1u : 0u;
        return Result<void>::Success();
    }

    uint32 errors = 0;
};

struct CapturedErrors {
    CapturedErrors() noexcept : logs(allocator, MakeConfig()) {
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
    ErrorCounter counter;
    LogSystem logs;
};

bool Near(double actual, double expected, double relative) noexcept {
    return math::Abs(actual - expected) <= relative * math::Max(math::Abs(expected), 1.0e-12);
}

RenderHeterogeneousVolumeId Volume(uint32 index, uint32 generation = 1) noexcept {
    return RenderHeterogeneousVolumeId{SlotHandle{index, generation}};
}

RenderHeterogeneousVolumeDesc At(const Vec3d& location) noexcept {
    RenderHeterogeneousVolumeDesc desc;
    desc.localToWorld = Mat4d::Translation(location);
    return desc;
}

void Apply(RenderHeterogeneousVolumeTable& table, const SceneChangeList& changes) noexcept {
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

render::RenderView MakeView() noexcept {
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
    const HeterogeneousVolumeBounds corner = render::HeterogeneousVolumeLocalBounds(
        IntVec3(128, 64, 32), false);
    CHECK(corner.extent.x == 64.0 && corner.extent.y == 32.0 && corner.extent.z == 16.0);
    CHECK(corner.origin.x == 64.0 && corner.origin.y == 32.0 && corner.origin.z == 16.0);
    const HeterogeneousVolumeBounds centered = render::HeterogeneousVolumeLocalBounds(
        IntVec3(128, 64, 32), true);
    CHECK(centered.origin.x == 0.0 && centered.origin.y == 0.0 && centered.origin.z == 0.0);

    const HeterogeneousVolumeBounds same = render::HeterogeneousVolumeWorldBounds(
        centered, Mat4d::Identity(), Mat4d::Identity());
    CHECK(Near(same.extent.x, 64.0, 1.0e-12) && Near(same.extent.y, 32.0, 1.0e-12));

    // scale 2 instance 다음 world 이동이다(A × B는 A 먼저).
    const HeterogeneousVolumeBounds moved = render::HeterogeneousVolumeWorldBounds(
        centered, Mat4d::Scale(Vec3d(2.0, 2.0, 2.0)), Mat4d::Translation(Vec3d(100.0, 0.0, 0.0)));
    CHECK(Near(moved.origin.x, 100.0, 1.0e-12) && Near(moved.extent.x, 128.0, 1.0e-12) &&
          Near(moved.extent.z, 32.0, 1.0e-12));
    const HeterogeneousVolumeBounds turned = render::HeterogeneousVolumeWorldBounds(
        centered, Mat4d::Identity(),
        Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::HalfPi<double>).ToMatrix());
    CHECK(Near(turned.extent.x, 32.0, 1.0e-9) && Near(turned.extent.y, 64.0, 1.0e-9));

    CHECK(render::HeterogeneousVolumeMinimumVoxelSize(Vec3d(64.0, 32.0, 16.0),
                                                      IntVec3(128, 64, 32)) == 1.0f);
    CHECK(render::HeterogeneousVolumeMinimumVoxelSize(Vec3d(64.0, 64.0, 64.0),
                                                      IntVec3(128, 128, 32)) == 1.0f);
    CHECK(render::HeterogeneousVolumeMinimumVoxelSize(Vec3d(1.0e-6, 1.0, 1.0),
                                                      IntVec3(1, 1, 1)) ==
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
    CHECK(Near(render::HeterogeneousVolumeStepSize(Vec3(diagonal, diagonal, diagonal), -1.0f,
                                                   1.0f, extent, resolution),
               0.5 * PlatformMath::Sqrt(3.0), 1.0e-6));
    // 축마다 voxel이 달라도 가장 짧은 t다.
    CHECK(render::HeterogeneousVolumeStepSize(Vec3(1.0f, 0.0f, 0.0f), -1.0f, 1.0f,
                                              Vec3(64.0f, 8.0f, 8.0f), IntVec3(16, 128, 128)) ==
          4.0f);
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
    CHECK(Near(capped.stepSize, diagonal / 100.0, 1.0e-6));
    CHECK(capped.count ==
          static_cast<uint32>(PlatformMath::CeilToInt32(128.0f / capped.stepSize)));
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
    CHECK(!render::IntersectHeterogeneousVolumeBox(Vec3(30.0f, 0.0f, 0.0f),
                                                   Vec3(1.0f, 0.0f, 0.0f), origin, extent)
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
    CHECK(Near(glow.radiance.x, sum, ReferenceTolerance) &&
          Near(glow.radiance.y, 2.0 * sum, ReferenceTolerance) && glow.radiance.z == 0.0f);
    CHECK(Near(glow.transmittance.x, PlatformMath::Exp(-sigma * 100.0), ReferenceTolerance));
    // 연속 해 e(1 − e^(−σL))/σ와는 단계 오차(1% 안)만큼 다르다.
    CHECK(Near(glow.radiance.x, (1.0 - PlatformMath::Exp(-1.0)) / sigma, 0.01));

    HeterogeneousVolumeReferenceMedium lit;
    lit.extinction = Vec3(0.01f, 0.01f, 0.01f);
    lit.albedo = Vec3(0.8f, 0.8f, 0.8f);
    lit.lightLuminance = Vec3(10.0f, 10.0f, 10.0f);
    lit.toLight = Vec3(0.0f, 0.0f, 1.0f);
    lit.shadowTransmittance = false;
    const HeterogeneousVolumeReferenceResult unshadowed = render::EvaluateHeterogeneousVolumeBox(
        rayOrigin, rayDirection, boundsOrigin, extent, lit, steps, 0.0f, shadow);
    const double scattering = 10.0 * 0.8 * sigma / (4.0 * math::Pi<double>) * sum;
    CHECK(Near(unshadowed.radiance.x, scattering, ReferenceTolerance));

    // 광선이 box 중심(z = 0)을 지나 광원 쪽 출구까지 50이다: 표본마다 exp(−σ × 1 × 50)을 곱한다.
    lit.shadowTransmittance = true;
    const HeterogeneousVolumeReferenceResult shadowed = render::EvaluateHeterogeneousVolumeBox(
        rayOrigin, rayDirection, boundsOrigin, extent, lit, steps, 0.0f, shadow);
    CHECK(Near(shadowed.radiance.x, scattering * PlatformMath::Exp(-sigma * 50.0),
               ReferenceTolerance));

    HeterogeneousVolumeReferenceMedium opaque;
    opaque.extinction = Vec3(100.0f, 100.0f, 100.0f);
    opaque.emission = Vec3(1.0f, 1.0f, 1.0f);
    const HeterogeneousVolumeReferenceResult blocked = render::EvaluateHeterogeneousVolumeBox(
        rayOrigin, rayDirection, boundsOrigin, extent, opaque, steps, 0.0f, shadow);
    CHECK(blocked.steps == 1 && blocked.transmittance.x == 0.0f && blocked.radiance.x == 1.0f);

    const HeterogeneousVolumeReferenceResult missed = render::EvaluateHeterogeneousVolumeBox(
        Vec3(-100.0f, 80.0f, 0.0f), rayDirection, boundsOrigin, extent, emissive, steps, 0.0f,
        shadow);
    CHECK(missed.steps == 0 && missed.radiance.x == 0.0f && missed.transmittance.x == 1.0f);

    // jitter는 표본 위치만 민다(마지막 step이 남은 길이로 줄어 전체 구간은 같다).
    const HeterogeneousVolumeReferenceResult jittered = render::EvaluateHeterogeneousVolumeBox(
        rayOrigin, rayDirection, boundsOrigin, extent, emissive, steps, 0.5f, shadow);
    CHECK(Near(jittered.radiance.x, glow.radiance.x, 0.01));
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
    CHECK(Near(even.x, PlatformMath::Exp(-0.01 * 50.0), ReferenceTolerance));

    shadow.stepFactor = 3.0f;
    const Vec3 uneven = render::HeterogeneousVolumeReferenceShadowTransmittance(
        Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), boundsOrigin, extent, sigma, shadow);
    CHECK(Near(uneven.x, PlatformMath::Exp(-0.01 * 51.0), ReferenceTolerance));

    shadow.distance = 20.0f;
    const Vec3 near = render::HeterogeneousVolumeReferenceShadowTransmittance(
        Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), boundsOrigin, extent, sigma, shadow);
    CHECK(Near(near.x, PlatformMath::Exp(-0.01 * 21.0), ReferenceTolerance));

    // box 밖 광원 쪽이면 1, 불투명이면 0이다.
    const Vec3 outside = render::HeterogeneousVolumeReferenceShadowTransmittance(
        Vec3(0.0f, 0.0f, 80.0f), Vec3(0.0f, 0.0f, 1.0f), boundsOrigin, extent, sigma, shadow);
    CHECK(outside.x == 1.0f && outside.y == 1.0f && outside.z == 1.0f);
    const Vec3 opaque = render::HeterogeneousVolumeReferenceShadowTransmittance(
        Vec3(0.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, 1.0f), boundsOrigin, extent,
        Vec3(100.0f, 100.0f, 100.0f), shadow);
    CHECK(opaque.x == 0.0f && opaque.y == 0.0f && opaque.z == 0.0f);
}

// 켜는 조건은 설정·show flag·Deferred·반사 capture 아님이다(UE ShouldRenderHeterogeneousVolumesForView).
TEST(Renderer_HeterogeneousVolumesWanted) {
    render::HeterogeneousVolumeSettings settings;
    render::RenderView view = MakeView();
    CHECK(!render::HeterogeneousVolumesWanted(settings, view, false));
    view.renderPath = render::RenderPath::Deferred;
    CHECK(render::HeterogeneousVolumesWanted(settings, view, false));
    CHECK(!render::HeterogeneousVolumesWanted(settings, view, true));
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
    const render::RenderView view = MakeView();
    render::RenderLightTable lights(allocator);
    render::RenderLightDesc directional;
    directional.kind = render::RenderLightKind::Directional;
    directional.direction = Vec3d(0.0, 0.0, 1.0);
    render::RenderLightDesc rect = PointAt(Vec3d(1000.0, 0.0, 200.0), 500.0);
    rect.kind = render::RenderLightKind::Rect;
    rect.lightingChannels = 2;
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
    RenderHeterogeneousVolumeDesc volume = At(Vec3d(1000.0, 0.0, 0.0));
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
        At(Vec3d(3000.0, 0.0, 0.0)),    At(Vec3d(1000.0, 0.0, 0.0)), At(Vec3d(-2000.0, 0.0, 0.0)),
        At(Vec3d(1500.0, 0.0, 0.0)),    At(Vec3d(1500.0, 0.0, 0.0)), At(Vec3d(2000.0, 0.0, 100.0)),
        At(Vec3d(2000.0, 0.0, -100.0))};
    for (RenderHeterogeneousVolumeDesc& desc : descs) {
        desc.localBoundsExtent = Vec3(10.0f, 10.0f, 10.0f);
        desc.material = material;
    }

    descs[3].visible = false;
    descs[4].material = render::RenderMaterialId{};
    RenderHeterogeneousVolumeAdd volumeAdds[7];
    for (uint32 index = 0; index < 7; ++index) {
        volumeAdds[index] = {Volume(index), descs[index]};
    }

    RenderHeterogeneousVolumeTable table(allocator);
    SceneChangeList volumeChanges;
    volumeChanges.heterogeneousVolumeAdds = volumeAdds;
    Apply(table, volumeChanges);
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
    CapturedErrors logs;
    LogInstallScope installed(logs.logs);
    SystemAllocator allocator;
    RenderHeterogeneousVolumeTable table(allocator);
    const RenderHeterogeneousVolumeDesc defaults;
    CHECK(defaults.stepFactor == 1.0f && defaults.shadowStepFactor == 2.0f &&
          defaults.shadowBiasFactor == 0.5f && defaults.lightingDownsampleFactor == 2.0f &&
          defaults.voxelResolution == IntVec3(128, 128, 128) && defaults.visible &&
          defaults.material.IsNull() &&
          RenderHeterogeneousVolumeTable::ValidateDesc(defaults) == nullptr);

    const RenderHeterogeneousVolumeAdd adds[] = {{Volume(0), At(Vec3d(100.0, 0.0, 0.0))},
                                                 {Volume(2), At(Vec3d(200.0, 0.0, 0.0))}};
    SceneChangeList first;
    first.heterogeneousVolumeAdds = adds;
    Apply(table, first);
    CHECK(table.LiveCount() == 2 && table.IsRowAlive(0) && !table.IsRowAlive(1) &&
          table.IsRowAlive(2));

    RenderHeterogeneousVolumeDesc noResolution = At(Vec3d());
    noResolution.voxelResolution = IntVec3(0, 128, 128);
    RenderHeterogeneousVolumeDesc noStep = At(Vec3d());
    noStep.stepFactor = 0.0f;
    RenderHeterogeneousVolumeDesc notFinite = At(Vec3d());
    notFinite.localToWorld.At(0, 0) = platform::BitCast<double>(DoubleInfinityBits);
    RenderHeterogeneousVolumeDesc flat = At(Vec3d());
    flat.localBoundsExtent = Vec3(64.0f, 0.0f, 64.0f);
    const RenderHeterogeneousVolumeAdd badAdds[] = {{Volume(0, 2), At(Vec3d())},
                                                    {Volume(1), noResolution},
                                                    {Volume(3), noStep},
                                                    {Volume(4), notFinite},
                                                    {Volume(5), flat}};
    const RenderHeterogeneousVolumeUpdate updates[] = {{Volume(2), At(Vec3d(300.0, 0.0, 0.0))},
                                                       {Volume(1), At(Vec3d())}};
    const RenderHeterogeneousVolumeId removes[] = {Volume(0), Volume(6)};
    SceneChangeList second;
    second.heterogeneousVolumeAdds = badAdds;
    second.heterogeneousVolumeUpdates = updates;
    second.heterogeneousVolumeRemoves = removes;
    Apply(table, second);
    // 제거가 먼저라 Volume(0, 2) 추가는 받아들여진다(새 generation).
    CHECK(table.LiveCount() == 2 && table.Find(Volume(0, 2)) != nullptr &&
          table.Find(Volume(0)) == nullptr);
    CHECK(table.Find(Volume(2))->localToWorld.m[12] == 300.0);
    CHECK(table.ContractViolations() == 6 && logs.Errors() == 6);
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
        {"render.heterogeneous_volumes.light_type.rect", "0"}};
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
}

} // namespace rocks::test
