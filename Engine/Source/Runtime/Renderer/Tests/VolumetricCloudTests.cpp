#include "../../../../Shaders/Shared/VolumetricCloudNoiseDefinitions.h"
#include "../../../../Shaders/Shared/VolumetricCloudReconstructDefinitions.h"

#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <Renderer/HeightFog.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/VolumetricCloud.h>
#include <Renderer/VolumetricFog.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// VC1 시험이다(Docs/Design/Renderer 44.5a절): 층 기하(대기 있음·없음), 추적 구간(UE
// VolumetricCloud.usf:529–705), 표본 수, 이중 HG, 다중 산란 항, 상수 밀도 층 CPU 참조(해석 해),
// 렌더러 검사, CVar 기본값.
namespace rocks::test {
namespace volumetric_cloud_tests_file {

// km → cm다.
constexpr double CloudKm = 100000.0;

bool CloudNear(double value, double expected, double tolerance = 1.0e-6) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

bool CloudNearRelative(double value, double expected, double tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance * math::Abs(expected);
}

// UE 기본 구름(바닥 5 km, 두께 10 km, 행성 6360 km)이다.
render::RenderVolumetricCloudDesc DefaultCloud() noexcept {
    render::RenderVolumetricCloudDesc cloud;
    cloud.present = true;
    cloud.groundAlbedo = Vec3d(0.4, 0.4, 0.4);
    return cloud;
}

render::VolumetricCloudLayer DefaultLayer() noexcept {
    return render::VolumetricCloudLayerOf(DefaultCloud(), render::RenderSkyAtmosphereDesc{});
}

// 그림자 맵 콜백 시험 문맥이다: 광원 0이고 위치가 광선 위(방향 × 거리)·층 안(minCm–maxCm)이면
// opticalDepth, 아니면 NaN(결과를 망가뜨려 잘못된 호출을 드러낸다)이다.
struct CloudShadowProbe {
    double opticalDepth = 0.0;
    Vec3d direction;
    double minCm = 0.0;
    double maxCm = 0.0;
};

double CloudShadowProbeDepth(uint32 light, const Vec3d& translatedCm,
                             const void* context) noexcept {
    const CloudShadowProbe& probe = *static_cast<const CloudShadowProbe*>(context);
    const double along = Dot(translatedCm, probe.direction);
    const double off = (translatedCm - probe.direction * along).Length();
    const bool valid =
        light == 0 && off <= 1.0e-9 * along && along >= probe.minCm && along <= probe.maxCm;
    return valid ? probe.opticalDepth : platform::PlatformMath::QuietNaN<double>();
}

// 불투명 그림자 시험 콜백이다: 문맥의 값을 돌려주고 부른 수를 센다.
struct CloudOpaqueProbe {
    double visibility = 1.0;
    mutable uint32 calls = 0;
};

double CloudOpaqueProbeVisibility(const Vec3d& translatedCm, const void* context) noexcept {
    (void)translatedCm;
    const CloudOpaqueProbe& probe = *static_cast<const CloudOpaqueProbe*>(context);
    ++probe.calls;
    return probe.visibility;
}

// 표본마다 대기 투과율 시험 콜백이다(44.5f절 VC6f): 상수 값을 돌려주고 부른 수를 센다. 행성 기준
// 위치 반지름이 minKm–maxKm 밖이거나 광원 번호가 1을 넘으면 NaN이다.
struct CloudAtmosphereProbe {
    Vec3d value{1.0, 1.0, 1.0};
    double minKm = 0.0;
    double maxKm = 0.0;
    mutable uint32 calls = 0;
};

Vec3d CloudAtmosphereProbeValue(uint32 light, const Vec3d& planetPositionKm,
                                const void* context) noexcept {
    const CloudAtmosphereProbe& probe = *static_cast<const CloudAtmosphereProbe*>(context);
    ++probe.calls;
    const double radius = planetPositionKm.Length();
    const double invalid = platform::PlatformMath::QuietNaN<double>();
    return light < render::RenderAtmosphereLightCount && radius >= probe.minKm &&
                   radius <= probe.maxKm
               ? probe.value
               : Vec3d(invalid, invalid, invalid);
}

// 지면 기여·대기 투과율 시험 입력이다: 층 1–2 km, 원점에서 곧장 위, 바로 위 광원 0(조도 1, raw
// 2), 발광·sky 0이다.
render::VolumetricCloudLayerReferenceInput CloudLitInput() noexcept {
    render::RenderVolumetricCloudDesc cloud = DefaultCloud();
    cloud.layerBottomAltitudeKm = 1.0f;
    cloud.layerHeightKm = 1.0f;
    render::VolumetricCloudLayerReferenceInput input;
    input.layer = render::VolumetricCloudLayerOf(cloud, render::RenderSkyAtmosphereDesc{});
    input.cameraKm = Vec3d();
    input.direction = Vec3d(0.0, 0.0, 1.0);
    input.depthCm = 1.0e12;
    input.sampleCountMax = 64.0;
    input.settings.sampleMinCount = 64;
    input.shadowSampleCount = 10.0;
    input.shadowTracingDistanceCm = 15.0 * CloudKm;
    input.stopTracingTransmittanceThreshold = 0.005;
    input.extinction = Vec3d(0.001, 0.001, 0.001);
    input.albedo = Vec3d(0.5, 0.5, 0.5);
    input.lights[0].toLight = Vec3d(0.0, 0.0, 1.0);
    input.lights[0].illuminance = Vec3d(1.0, 1.0, 1.0);
    input.lights[0].rawIlluminance = Vec3d(2.0, 2.0, 2.0);
    input.lights[0].enabled = true;
    input.groundAlbedo = Vec3d(0.4, 0.4, 0.4);
    return input;
}

bool CloudSameColor(const Vec4d& left, const Vec4d& right) noexcept {
    return left.x == right.x && left.y == right.y && left.z == right.z && left.w == right.w;
}

} // namespace volumetric_cloud_tests_file

using namespace volumetric_cloud_tests_file;

// raw 조도·표본마다 대기 투과율 상수(44.5f절 VC6f): raw 조도 rgb, 광원 0의 w가 표본마다 칸이다.
TEST(Renderer_VolumetricCloudConstantsRawIlluminance) {
    render::VolumetricCloudViewInputs view;
    view.traceSize = IntVec2(64, 64);
    view.lights[0].enabled = true;
    view.lights[0].rawIlluminance = Vec3d(1.0, 2.0, 3.0);
    view.lights[1].enabled = true;
    view.lights[1].rawIlluminance = Vec3d(4.0, 5.0, 6.0);
    view.perSampleAtmosphereTransmittance = true;
    const render::VolumetricCloudConstants on = render::ComputeVolumetricCloudConstants(
        DefaultCloud(), render::RenderSkyAtmosphereDesc{}, render::VolumetricCloudSettings{}, view);
    CHECK(on.cloudLight0RawIlluminance.x == 1.0f && on.cloudLight0RawIlluminance.y == 2.0f &&
          on.cloudLight0RawIlluminance.z == 3.0f && on.cloudLight0RawIlluminance.w == 1.0f);
    CHECK(on.cloudLight1RawIlluminance.x == 4.0f && on.cloudLight1RawIlluminance.z == 6.0f &&
          on.cloudLight1RawIlluminance.w == 0.0f);
    view.perSampleAtmosphereTransmittance = false;
    const render::VolumetricCloudConstants off = render::ComputeVolumetricCloudConstants(
        DefaultCloud(), render::RenderSkyAtmosphereDesc{}, render::VolumetricCloudSettings{}, view);
    CHECK(off.cloudLight0RawIlluminance.x == 1.0f && off.cloudLight0RawIlluminance.w == 0.0f);
}

// 표본마다 대기 투과율(44.5f절 VC6f — UE :922–944): (1) 콜백이 1이면 없음과 byte 같고 층 안
// 표본에서만 불린다, (2) 상수 0.5면 광원 조도 반(발광·sky 0)과 같고 투과율은 그대로다, (3) 꺼진
// 광원은 부르지 않는다.
TEST(Renderer_VolumetricCloudLayerReferenceAtmosphereTransmittance) {
    render::VolumetricCloudLayerReferenceInput input = CloudLitInput();
    const render::VolumetricCloudLayerReferenceResult plain =
        render::EvaluateVolumetricCloudLayerReference(input);
    CloudAtmosphereProbe probe;
    probe.minKm = input.layer.bottomRadiusKm;
    probe.maxKm = input.layer.topRadiusKm;
    input.atmosphereTransmittance = &CloudAtmosphereProbeValue;
    input.atmosphereTransmittanceContext = &probe;
    const render::VolumetricCloudLayerReferenceResult one =
        render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(CloudSameColor(one.color, plain.color) && probe.calls > 0);

    probe.value = Vec3d(0.5, 0.5, 0.5);
    const render::VolumetricCloudLayerReferenceResult half =
        render::EvaluateVolumetricCloudLayerReference(input);
    input.atmosphereTransmittance = nullptr;
    input.lights[0].illuminance = Vec3d(0.5, 0.5, 0.5);
    const render::VolumetricCloudLayerReferenceResult dim =
        render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(CloudNearRelative(half.color.x, dim.color.x, 1.0e-12) && half.color.w == plain.color.w);
    CHECK(half.color.x < plain.color.x && half.color.x > 0.0);

    input.atmosphereTransmittance = &CloudAtmosphereProbeValue;
    input.lights[0].enabled = false;
    probe.calls = 0;
    (void)render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(probe.calls == 0);
}

// 지면 기여(44.5f절 VC6f — UE :967–1036): (1) 켜면 밝아지고 투과율은 그대로다, (2) 지면 albedo 두
// 배면 증분이 두 배, 0이면 끔과 byte 같다, (3) 광원 0이 지평 아래면 끔과 같다, (4) 구름 조도가
// 0이어도 raw 조도로 더한다, (5) raw 조도가 반이면 증분이 반이다.
TEST(Renderer_VolumetricCloudLayerReferenceGroundContribution) {
    render::VolumetricCloudLayerReferenceInput input = CloudLitInput();
    const render::VolumetricCloudLayerReferenceResult plain =
        render::EvaluateVolumetricCloudLayerReference(input);
    input.groundContribution = true;
    const render::VolumetricCloudLayerReferenceResult ground =
        render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(ground.color.x > plain.color.x && ground.color.w == plain.color.w);

    input.groundAlbedo = Vec3d(0.8, 0.8, 0.8);
    const render::VolumetricCloudLayerReferenceResult doubled =
        render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(CloudNearRelative(doubled.color.x - plain.color.x, 2.0 * (ground.color.x - plain.color.x),
                            1.0e-9));
    input.groundAlbedo = Vec3d();
    CHECK(CloudSameColor(render::EvaluateVolumetricCloudLayerReference(input).color, plain.color));

    input.groundAlbedo = Vec3d(0.4, 0.4, 0.4);
    input.lights[0].toLight = Vec3d(0.0, 0.6, -0.8);
    const render::VolumetricCloudLayerReferenceResult below =
        render::EvaluateVolumetricCloudLayerReference(input);
    input.groundContribution = false;
    CHECK(CloudSameColor(below.color, render::EvaluateVolumetricCloudLayerReference(input).color));

    input.lights[0].toLight = Vec3d(0.0, 0.0, 1.0);
    input.lights[0].illuminance = Vec3d();
    const render::VolumetricCloudLayerReferenceResult dark =
        render::EvaluateVolumetricCloudLayerReference(input);
    input.groundContribution = true;
    const render::VolumetricCloudLayerReferenceResult darkGround =
        render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(darkGround.color.x > dark.color.x);

    input.lights[0].illuminance = Vec3d(1.0, 1.0, 1.0);
    input.lights[0].rawIlluminance = Vec3d(1.0, 1.0, 1.0);
    const render::VolumetricCloudLayerReferenceResult halfRaw =
        render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(CloudNearRelative(halfRaw.color.x - plain.color.x, 0.5 * (ground.color.x - plain.color.x),
                            1.0e-9));
}

// 대기가 없으면 중심 (0, 0, −6360)·구름 행성 반지름, 있으면 대기 중심·바닥 반지름이다. 거리는
// km × 1e5 cm다.
TEST(Renderer_VolumetricCloudLayer) {
    render::VolumetricCloudLayer layer = DefaultLayer();
    CHECK(CloudNear(layer.centerKm.z, -6360.0) && CloudNear(layer.centerKm.x, 0.0));
    CHECK(CloudNear(layer.bottomRadiusKm, 6365.0) && CloudNear(layer.topRadiusKm, 6375.0));
    CHECK(CloudNear(layer.tracingStartMaxDistanceCm, 350.0 * CloudKm));
    CHECK(CloudNear(layer.tracingMaxDistanceCm, 50.0 * CloudKm));
    CHECK(CloudNear(layer.tracingStartDistanceFromCameraCm, 0.0));

    render::RenderSkyAtmosphereDesc atmosphere;
    atmosphere.present = true;
    atmosphere.bottomRadiusKm = 6000.0f;
    atmosphere.planetCenterKm = Vec3d(1.0, 2.0, -6000.0);
    layer = render::VolumetricCloudLayerOf(DefaultCloud(), atmosphere);
    CHECK(CloudNear(layer.planetRadiusKm, 6000.0) && CloudNear(layer.centerKm.y, 2.0));
    CHECK(CloudNear(layer.bottomRadiusKm, 6005.0) && CloudNear(layer.topRadiusKm, 6015.0));
}

// 층 아래·안·위 카메라와 수평 광선, 시작 최대 거리, 최대 거리 방식 둘, 시작 거리, 깊이 시험이다.
TEST(Renderer_VolumetricCloudTraceRange) {
    const Vec3d up(0.0, 0.0, 1.0);
    const Vec3d down(0.0, 0.0, -1.0);
    const Vec3d horizontal(1.0, 0.0, 0.0);
    render::VolumetricCloudLayer layer = DefaultLayer();

    // 층 아래에서 위로: 바닥 5 km에서 꼭대기 15 km까지다.
    render::VolumetricCloudTraceRange range =
        render::ComputeVolumetricCloudTraceRange(layer, Vec3d(), up, false, 0.0);
    CHECK(range.trace);
    CHECK(CloudNear(range.tMinCm, 5.0 * CloudKm, 1.0e-3) &&
          CloudNear(range.tMaxCm, 15.0 * CloudKm, 1.0e-3));
    // 층 안(10 km)에서 위로: 카메라에서 꼭대기 5 km까지다.
    range = render::ComputeVolumetricCloudTraceRange(layer, Vec3d(0.0, 0.0, 10.0), up, false, 0.0);
    CHECK(range.trace && CloudNear(range.tMinCm, 0.0) &&
          CloudNear(range.tMaxCm, 5.0 * CloudKm, 1.0e-3));
    // 층 위(20 km)에서 아래로: 꼭대기 5 km에서 바닥 15 km까지다.
    range =
        render::ComputeVolumetricCloudTraceRange(layer, Vec3d(0.0, 0.0, 20.0), down, false, 0.0);
    CHECK(range.trace && CloudNear(range.tMinCm, 5.0 * CloudKm, 1.0e-3) &&
          CloudNear(range.tMaxCm, 15.0 * CloudKm, 1.0e-3));

    // 지면에서 수평: 바닥 구 √(6365² − 6360²) km에서 들어가 층 진입점 + 50 km로 자른다.
    const double horizontalEntry =
        platform::PlatformMath::Sqrt(6365.0 * 6365.0 - 6360.0 * 6360.0) * CloudKm;
    range = render::ComputeVolumetricCloudTraceRange(layer, Vec3d(), horizontal, false, 0.0);
    CHECK(range.trace && CloudNearRelative(range.tMinCm, horizontalEntry, 1.0e-9));
    CHECK(CloudNearRelative(range.tMaxCm, horizontalEntry + 50.0 * CloudKm, 1.0e-9));
    // 진입이 시작 최대 거리(200 km)보다 멀면 그리지 않는다.
    render::RenderVolumetricCloudDesc cloud = DefaultCloud();
    cloud.tracingStartMaxDistanceKm = 200.0f;
    layer = render::VolumetricCloudLayerOf(cloud, render::RenderSkyAtmosphereDesc{});
    CHECK(!render::ComputeVolumetricCloudTraceRange(layer, Vec3d(), horizontal, false, 0.0).trace);

    // 카메라 기준 최대 거리: 수평은 진입(252 km)이 50 km보다 멀어 구간 0이라 그리지 않고, 위로는
    // 최대 거리(10 km)에서 자른다.
    cloud = DefaultCloud();
    cloud.tracingMaxDistanceMode =
        render::RenderVolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView;
    layer = render::VolumetricCloudLayerOf(cloud, render::RenderSkyAtmosphereDesc{});
    CHECK(!render::ComputeVolumetricCloudTraceRange(layer, Vec3d(), horizontal, false, 0.0).trace);
    cloud.tracingMaxDistanceKm = 10.0f;
    layer = render::VolumetricCloudLayerOf(cloud, render::RenderSkyAtmosphereDesc{});
    range = render::ComputeVolumetricCloudTraceRange(layer, Vec3d(), up, false, 0.0);
    CHECK(range.trace && CloudNear(range.tMinCm, 5.0 * CloudKm, 1.0e-3) &&
          CloudNear(range.tMaxCm, 10.0 * CloudKm, 1.0e-3));
    // 층 위에서 아래로 보며 먼 바닥 해가 최대 거리 안이면(작은 행성 — 반지름 1 km) 꼭대기 먼
    // 해까지 다시 들어가 추적한다.
    cloud = DefaultCloud();
    cloud.planetRadiusKm = 1.0f;
    cloud.layerBottomAltitudeKm = 1.0f;
    cloud.layerHeightKm = 1.0f;
    cloud.tracingMaxDistanceMode =
        render::RenderVolumetricCloudTracingMaxDistanceMode::DistanceFromPointOfView;
    layer = render::VolumetricCloudLayerOf(cloud, render::RenderSkyAtmosphereDesc{});
    // 중심 (0, 0, −1), 바닥 반지름 2, 꼭대기 3이다. z = 3(중심에서 4)에서 아래로: 꼭대기 1·7,
    // 바닥 2·6 km다.
    range = render::ComputeVolumetricCloudTraceRange(layer, Vec3d(0.0, 0.0, 3.0), down, false, 0.0);
    CHECK(range.trace && CloudNear(range.tMinCm, 1.0 * CloudKm, 1.0e-3) &&
          CloudNear(range.tMaxCm, 7.0 * CloudKm, 1.0e-3));

    // 시작 거리 7 km면 TMin이 7 km다.
    cloud = DefaultCloud();
    cloud.tracingStartDistanceFromCameraKm = 7.0f;
    layer = render::VolumetricCloudLayerOf(cloud, render::RenderSkyAtmosphereDesc{});
    range = render::ComputeVolumetricCloudTraceRange(layer, Vec3d(), up, false, 0.0);
    CHECK(range.trace && CloudNear(range.tMinCm, 7.0 * CloudKm, 1.0e-3) &&
          CloudNear(range.tMaxCm, 15.0 * CloudKm, 1.0e-3));

    // 깊이 시험: 층 앞(3 km)이면 그리지 않고, 층 안(8 km)이면 그 거리에서 자른다.
    layer = DefaultLayer();
    CHECK(!render::ComputeVolumetricCloudTraceRange(layer, Vec3d(), up, true, 3.0 * CloudKm).trace);
    range = render::ComputeVolumetricCloudTraceRange(layer, Vec3d(), up, true, 8.0 * CloudKm);
    CHECK(range.trace && CloudNear(range.tMaxCm, 8.0 * CloudKm, 1.0e-3));
    // 깊이 시험을 끄면 깊이를 보지 않는다.
    range = render::ComputeVolumetricCloudTraceRange(layer, Vec3d(), up, false, 3.0 * CloudKm);
    CHECK(range.trace && CloudNear(range.tMaxCm, 15.0 * CloudKm, 1.0e-3));

    // 꼭대기 구와 만나지 않으면 그리지 않는다.
    CHECK(!render::ComputeVolumetricCloudTraceRange(layer, Vec3d(0.0, 0.0, 20000.0), horizontal,
                                                    false, 0.0)
               .trace);
}

// 직교 구간(44.5f절 VC6e — UE VolumetricCloud.usf:563–569·:626): 깊이 시험이면 꼭대기 구 안 원점은
// 그리지 않고(깊이 시험을 끄면 그린다), 바깥 원점은 tMax < 먼 평면일 때만 깊이로 자르거나 끝낸다.
// 원근은 꼭대기 구 안에서도 그린다.
TEST(Renderer_VolumetricCloudTraceRangeOrthographic) {
    const Vec3d down(0.0, 0.0, -1.0);
    const render::VolumetricCloudLayer layer = DefaultLayer();
    const double sky = 1.0e9;
    const double far = 21.0 * CloudKm;
    const double nearFar = 10.0 * CloudKm;
    // 층 안(10 km) 원점이다.
    const Vec3d inside(0.0, 0.0, 10.0);
    CHECK(
        !render::ComputeVolumetricCloudTraceRange(layer, inside, down, true, sky, true, far).trace);
    render::VolumetricCloudTraceRange range =
        render::ComputeVolumetricCloudTraceRange(layer, inside, down, false, sky, true, far);
    CHECK(range.trace && CloudNear(range.tMinCm, 0.0) &&
          CloudNear(range.tMaxCm, 5.0 * CloudKm, 1.0e-3));
    range = render::ComputeVolumetricCloudTraceRange(layer, inside, down, true, sky);
    CHECK(range.trace && CloudNear(range.tMaxCm, 5.0 * CloudKm, 1.0e-3));

    // 층 위(20 km) 원점: 꼭대기 5 km·바닥 15 km다. tMax 15 km < 먼 평면 21 km면 깊이 8 km에서
    // 자르고 깊이 3 km(층 앞)면 그리지 않는다. 먼 평면 10 km면 깊이를 보지 않는다.
    const Vec3d above(0.0, 0.0, 20.0);
    range = render::ComputeVolumetricCloudTraceRange(layer, above, down, true, 8.0 * CloudKm, true,
                                                     far);
    CHECK(range.trace && CloudNear(range.tMinCm, 5.0 * CloudKm, 1.0e-3) &&
          CloudNear(range.tMaxCm, 8.0 * CloudKm, 1.0e-3));
    CHECK(!render::ComputeVolumetricCloudTraceRange(layer, above, down, true, 3.0 * CloudKm, true,
                                                    far)
               .trace);
    range = render::ComputeVolumetricCloudTraceRange(layer, above, down, true, 8.0 * CloudKm, true,
                                                     nearFar);
    CHECK(range.trace && CloudNear(range.tMaxCm, 15.0 * CloudKm, 1.0e-3));
    range = render::ComputeVolumetricCloudTraceRange(layer, above, down, true, 3.0 * CloudKm, true,
                                                     nearFar);
    CHECK(range.trace && CloudNear(range.tMinCm, 5.0 * CloudKm, 1.0e-3));
}

// 최대 = max(2, min(96 × 배율, CVar 최대)), 수 = max(최소, 최대 × saturate(구간 ÷ 15 km))를 내리고
// clamp 수로 자른다.
TEST(Renderer_VolumetricCloudSampleCount) {
    render::VolumetricCloudSettings settings;
    render::RenderVolumetricCloudDesc cloud = DefaultCloud();
    CHECK(CloudNear(render::VolumetricCloudSampleCountMax(settings, cloud, false), 96.0));
    CHECK(CloudNear(render::VolumetricCloudSampleCountMax(settings, cloud, true), 80.0));
    cloud.viewSampleCountScale = 10.0f;
    CHECK(CloudNear(render::VolumetricCloudSampleCountMax(settings, cloud, false), 768.0));
    cloud.viewSampleCountScale = 0.01f;
    CHECK(CloudNear(render::VolumetricCloudSampleCountMax(settings, cloud, false), 2.0));
    cloud.reflectionViewSampleCountScale = 0.5f;
    CHECK(CloudNear(render::VolumetricCloudSampleCountMax(settings, cloud, true), 48.0));

    CHECK(render::VolumetricCloudSampleCount(0.0, settings, 96.0).evaluated == 2);
    CHECK(render::VolumetricCloudSampleCount(7.5 * CloudKm, settings, 96.0).evaluated == 48);
    CHECK(render::VolumetricCloudSampleCount(30.0 * CloudKm, settings, 96.0).traced == 96);
    // 내림이다(96 × 0.3 = 28.8 → 28).
    CHECK(render::VolumetricCloudSampleCount(4.5 * CloudKm, settings, 96.0).evaluated == 28);
    // clamp는 루프 수만 자르고 step을 정하는 평가 수는 그대로다.
    settings.sampleClampCount = 10;
    const render::VolumetricCloudSampleCounts clamped =
        render::VolumetricCloudSampleCount(30.0 * CloudKm, settings, 96.0);
    CHECK(clamped.evaluated == 96 && clamped.traced == 10);
    settings.sampleClampCount = render::VolumetricCloudDefaultSampleClampCount;
    settings.sampleMinCount = 60;
    CHECK(render::VolumetricCloudSampleCount(7.5 * CloudKm, settings, 96.0).traced == 60);
}

// blend 0·1은 단일 HG(−cosθ)이고, g는 ±0.999로 자르며, 반은 평균이다.
TEST(Renderer_VolumetricCloudPhase) {
    const double cosTheta = 0.3;
    const double first = render::VolumetricFogPhase(0.6, -cosTheta);
    const double second = render::VolumetricFogPhase(-0.2, -cosTheta);
    CHECK(CloudNear(render::VolumetricCloudPhase(cosTheta, 0.6, -0.2, 0.0), first, 1.0e-12));
    CHECK(CloudNear(render::VolumetricCloudPhase(cosTheta, 0.6, -0.2, 1.0), second, 1.0e-12));
    CHECK(CloudNear(render::VolumetricCloudPhase(cosTheta, 0.6, -0.2, 0.5), 0.5 * (first + second),
                    1.0e-12));
    CHECK(CloudNear(render::VolumetricCloudPhase(cosTheta, 0.6, -0.2, 3.0), second, 1.0e-12));
    CHECK(CloudNear(render::VolumetricCloudPhase(cosTheta, 2.0, 0.0, 0.0),
                    render::VolumetricFogPhase(render::VolumetricCloudMaxPhaseG, -cosTheta),
                    1.0e-9));
    // 광원 쪽을 보면(cos 1 — 빛이 광선 반대로 온다) 앞 산란이라 위상이 가장 크다.
    CHECK(render::VolumetricCloudPhase(1.0, 0.6, 0.6, 0.0) >
          render::VolumetricCloudPhase(-1.0, 0.6, 0.6, 0.0));
}

// 항 i는 앞 항 × 배율(배율은 항마다 제곱), 위상은 lerp(등방, 기본, 위상 배율^(2^(i−1)))이다.
TEST(Renderer_VolumetricCloudOctaves) {
    const double iso = 1.0 / (4.0 * 3.14159265358979323846);
    const double base = 0.3;
    render::VolumetricCloudOctaves octaves = render::ComputeVolumetricCloudOctaves(
        Vec3d(0.5, 0.5, 0.5), Vec3d(2.0, 4.0, 2.0), 0.5, 0.25, 0.5, 2, base);
    REQUIRE(octaves.count == 3);
    CHECK(CloudNear(octaves.octaves[0].scattering.x, 1.0) &&
          CloudNear(octaves.octaves[0].scattering.y, 2.0));
    CHECK(CloudNear(octaves.octaves[0].extinction.y, 4.0) &&
          CloudNear(octaves.octaves[0].phase, base));
    CHECK(CloudNear(octaves.octaves[1].scattering.x, 0.5) &&
          CloudNear(octaves.octaves[1].extinction.x, 0.5));
    CHECK(CloudNear(octaves.octaves[1].phase, iso + (base - iso) * 0.5, 1.0e-12));
    CHECK(CloudNear(octaves.octaves[2].scattering.x, 0.5 * 0.25) &&
          CloudNear(octaves.octaves[2].extinction.x, 0.5 * 0.0625));
    CHECK(CloudNear(octaves.octaves[2].phase, iso + (base - iso) * 0.25, 1.0e-12));
    // octave 수는 둘까지다.
    octaves = render::ComputeVolumetricCloudOctaves(Vec3d(1.0, 1.0, 1.0), Vec3d(1.0, 1.0, 1.0), 1.0,
                                                    1.0, 1.0, 5, base);
    CHECK(octaves.count == render::VolumetricCloudMaxOctaveCount);
    octaves = render::ComputeVolumetricCloudOctaves(Vec3d(1.0, 1.0, 1.0), Vec3d(1.0, 1.0, 1.0), 1.0,
                                                    1.0, 1.0, 0, base);
    CHECK(octaves.count == 1);
}

// 상수 밀도 층(두께 1 km, σt 0.001/m, albedo 1)을 아래에서 위로, 광원도 위: 단일 산란 해석 해 L =
// σs·E·P·H·e^(−σt·H) = P/e, 투과율 e^(−1)이다. 광원이 수평 아래면 0이고, 멈춤 문턱이 넘으면 일찍
// 멈춘다.
TEST(Renderer_VolumetricCloudSlabReference) {
    render::VolumetricCloudSlabInput input;
    input.bottomCm = 0.0;
    input.topCm = 100000.0;
    input.albedo = Vec3d(1.0, 1.0, 1.0);
    input.extinction = Vec3d(0.001, 0.001, 0.001);
    input.originCm = Vec3d(0.0, 0.0, -1000.0);
    input.direction = Vec3d(0.0, 0.0, 1.0);
    input.tMinCm = 1000.0;
    input.tMaxCm = 101000.0;
    input.sampleCount = 768;
    input.toLight = Vec3d(0.0, 0.0, 1.0);
    input.lightIlluminance = Vec3d(1.0, 2.0, 3.0);
    const double phase = render::VolumetricCloudPhase(1.0, 0.0, 0.0, 0.0);
    const double inverseE = platform::PlatformMath::Exp(-1.0);
    render::VolumetricCloudSlabResult result = render::EvaluateVolumetricCloudSlab(input);
    CHECK(CloudNearRelative(result.transmittance.x, inverseE, 1.0e-9));
    CHECK(CloudNearRelative(result.luminance.x, phase * inverseE, 1.0e-6));
    CHECK(CloudNearRelative(result.luminance.z, 3.0 * phase * inverseE, 1.0e-6));

    // 층 밖에서 시작해도(아래 10 m부터) 층 안 표본만 센다 — 투과율이 e^(−1)에 가깝다.
    input.tMinCm = 0.0;
    result = render::EvaluateVolumetricCloudSlab(input);
    CHECK(CloudNearRelative(result.transmittance.x, inverseE, 2.0e-3));

    // 광원이 수평 아래면 휘도 0, 투과율은 그대로다.
    input.tMinCm = 1000.0;
    input.toLight = Vec3d(0.0, 0.0, -1.0);
    result = render::EvaluateVolumetricCloudSlab(input);
    CHECK(CloudNear(result.luminance.x, 0.0, 1.0e-15));
    CHECK(CloudNearRelative(result.transmittance.x, inverseE, 1.0e-9));

    // 멈춤 문턱 0.9: 모든 채널이 0.9 아래로 내려간 표본에서 멈춘다.
    input.toLight = Vec3d(0.0, 0.0, 1.0);
    input.stopTracingTransmittanceThreshold = 0.9;
    result = render::EvaluateVolumetricCloudSlab(input);
    CHECK(result.transmittance.x < 0.9 && result.transmittance.x > 0.89);

    // 추적 수가 평가 수의 반이면 step은 그대로라 앞 반만 지난다(투과율 e^(−1/2)).
    input.stopTracingTransmittanceThreshold = 0.0;
    input.tracedSampleCount = input.sampleCount / 2;
    result = render::EvaluateVolumetricCloudSlab(input);
    CHECK(CloudNearRelative(result.transmittance.x, platform::PlatformMath::Exp(-0.5), 1.0e-9));

    // 발광은 모든 다중 산란 항에 더한다: 광원이 없고 항 배율이 1이면 항 셋은 항 하나의 세 배다.
    input.tracedSampleCount = 0;
    input.toLight = Vec3d(0.0, 0.0, -1.0);
    input.emissive = Vec3d(0.002, 0.002, 0.002);
    const render::VolumetricCloudSlabResult single = render::EvaluateVolumetricCloudSlab(input);
    input.octaveCount = 2;
    result = render::EvaluateVolumetricCloudSlab(input);
    CHECK(single.luminance.x > 0.0);
    CHECK(CloudNearRelative(result.luminance.x, 3.0 * single.luminance.x, 1.0e-12));
}

// 렌더러 검사는 present일 때만 값을 보고(유한·양수·[0, 1]·알려진 방식), 어긋나면 이유를 준다.
TEST(Renderer_VolumetricCloudValidation) {
    render::RenderVolumetricCloudDesc cloud = DefaultCloud();
    CHECK(render::RenderLightTable::ValidateVolumetricCloud(cloud) == nullptr);
    cloud.layerHeightKm = 0.0f;
    CHECK(render::RenderLightTable::ValidateVolumetricCloud(cloud) != nullptr);
    cloud.present = false;
    CHECK(render::RenderLightTable::ValidateVolumetricCloud(cloud) == nullptr);
    cloud = DefaultCloud();
    cloud.stopTracingTransmittanceThreshold = 1.5f;
    CHECK(render::RenderLightTable::ValidateVolumetricCloud(cloud) != nullptr);
    cloud = DefaultCloud();
    cloud.tracingStartDistanceFromCameraKm = -1.0f;
    CHECK(render::RenderLightTable::ValidateVolumetricCloud(cloud) != nullptr);
    cloud = DefaultCloud();
    cloud.layerBottomAltitudeKm = -2.0f;
    CHECK(render::RenderLightTable::ValidateVolumetricCloud(cloud) == nullptr);
    cloud.groundAlbedo = Vec3d(-0.1, 0.0, 0.0);
    CHECK(render::RenderLightTable::ValidateVolumetricCloud(cloud) != nullptr);
    cloud = DefaultCloud();
    cloud.tracingMaxDistanceMode =
        static_cast<render::RenderVolumetricCloudTracingMaxDistanceMode>(9);
    CHECK(render::RenderLightTable::ValidateVolumetricCloud(cloud) != nullptr);
}

// CVar 기본값은 UE 기본이고 설정 층 값을 따른다.
TEST(Renderer_VolumetricCloudSettingsFromCVars) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const render::VolumetricCloudSettings cloud = render::VolumetricCloudSettingsFromCVars();
        CHECK(cloud.enabled);
        CHECK(cloud.distanceToSampleMaxCount == 15.0f && cloud.sampleMinCount == 2);
        CHECK(cloud.sampleClampCount == render::VolumetricCloudDefaultSampleClampCount);
        CHECK(cloud.viewRaySampleMaxCount == 768.0f && cloud.reflectionRaySampleMaxCount == 80.0f);
        // 반사 view 그림자 표본 수 최대(44.5f절 VC6c2 — UE 24)다.
        CHECK(cloud.shadowReflectionRaySampleMaxCount == 24.0f);
        CHECK(cloud.shadowOccludedSampleReduction == 0.0f);
        CHECK(cloud.nearSampleSpacing == 8.0f);
        CHECK(cloud.stepSizeOnZeroConservativeDensity == 1);
        // 반투명·물 정점 구름 그림자(44.5d절 VC4b3b — UE 기본 0)다.
        CHECK(!cloud.cloudShadowOnForwardLitTranslucent && !cloud.cloudShadowOnSingleLayerWater);
        // 실시간 sky light capture 구름 해상도 나눔(44.5f절 VC6d1 — UE 기본 2)이다.
        CHECK(cloud.skyCaptureResolutionDivider ==
              render::VolumetricCloudSkyCaptureDefaultResolutionDivider);
        // 실시간 sky light capture 불투명 그림자(44.5f절 VC6d3 — UE 기본 0)다.
        CHECK(!cloud.skyCaptureShadowFromOpaque);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "render.volumetric_cloud",
                                  "0"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.volumetric_cloud.view_ray_sample_max_count", "256"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.volumetric_cloud.shadow.occluded_sample_reduction",
                                  "0.75"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.volumetric_cloud.near_sample_spacing", "0"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const render::VolumetricCloudSettings cloud = render::VolumetricCloudSettingsFromCVars();
    CHECK(!cloud.enabled && cloud.viewRaySampleMaxCount == 256.0f);
    CHECK(cloud.shadowOccludedSampleReduction == 0.75f);
    CHECK(cloud.nearSampleSpacing == 0.0f);
    CHECK(cloud.shadowViewRaySampleMaxCount == 80.0f && cloud.distantSkyLightSampling &&
          cloud.atmosphericLightsSampling && cloud.aerialPerspectiveSampling);
    CHECK(cloud.renderTargetMode == 0 && cloud.minDistanceKmToEnableReprojection == 0.0f &&
          !cloud.reprojectionBoxConstraint);
    // min/max disocclusion 끄는 거리(44.5g절 VC8c — UE 기본 5 km).
    CHECK(cloud.minDistanceKmToDisableDisocclusion == 5.0f);
    // Mode 2 재구성 배율(44.5g절 VC8e1 — UE r.VolumetricRenderTarget.Scale 기본 1)이다.
    CHECK(cloud.renderTargetScale == render::VolumetricRenderTargetDefaultScale &&
          render::VolumetricRenderTargetDefaultScale == 1.0f &&
          render::VolumetricRenderTargetMinScale == 0.1f);
    // 구름 안개(44.5f절 VC6b — UE 기본 늦게 1·모든 픽셀 0).
    CHECK(cloud.applyFogLate && !cloud.applyFogOnAllPixel);
    // 고품질 공중 원근(44.5f절 VC6h1 — UE 기본 0).
    CHECK(!cloud.highQualityAerialPerspective);
    // 빈 공간 건너뛰기(44.5h절 VC7a — UE 기본 끔·40 km·bias 0·모서리 켬).
    CHECK(!cloud.emptySpaceSkipping && cloud.emptySpaceSkippingVolumeDepthKm == 40.0f &&
          cloud.emptySpaceSkippingStartTracingSliceBias == 0.0f &&
          cloud.emptySpaceSkippingSampleCorners);
    // local 광원 표본(44.5h절 VC7b — UE 기본 끔·그림자 표본 12).
    CHECK(!cloud.localLightsSampling && cloud.localLightsShadowSampleCount == 12.0f);
    // 반투명 위 구름 soft blending(44.5f절 VC6h2 — UE 기본 0.5 km).
    CHECK(cloud.softBlendingDistanceOnTranslucentKm == 0.5f);
    // 늦은 안개의 반투명 위 구름(44.5f절 VC6h3 — UE 기본 0).
    CHECK(!cloud.applyFogLateCloudOnTranslucent);
    // 구름 그림자 맵(44.5d절 VC4 — UE 기본값).
    CHECK(cloud.shadowMap && cloud.shadowMapSnapLength == 20.0f && cloud.shadowMapSnapToPixelGrid);
    CHECK(cloud.shadowMapRaySampleMaxCount == 128.0f &&
          cloud.shadowMapLightDistanceOverride == 0.0f);
    CHECK(cloud.shadowMapRaySampleHorizonMultiplier == 2.0f &&
          cloud.shadowMapMaxResolution == 2048);
    CHECK(cloud.shadowMapSpatialFiltering == 1 && cloud.shadowMapTemporalNewFrameWeight == 1.0f);
    // 구름 불투명 그림자(44.5d절 VC4b2 — UE 기본 1).
    CHECK(cloud.sampleAtmosphericLightShadowmap &&
          render::SkyAtmosphereSampleLightShadowmapSetting());

    test::config::ConfigFixture off(test::config::DevelopmentRules());
    config::ConfigContext& offContext = off.Context();
    REQUIRE(render::RegisterRendererSettings(offContext));
    REQUIRE(offContext.AddAssignment(
        config::ConfigLayer::Session, "test",
        "render.volumetric_cloud.shadow.sample_atmospheric_light_shadowmap", "0"));
    REQUIRE(offContext.AddAssignment(config::ConfigLayer::Session, "test",
                                     "render.sky_atmosphere.sample_light_shadowmap", "0"));
    REQUIRE(offContext.Sync());
    REQUIRE(offContext.CompleteStartup());
    CHECK(!render::VolumetricCloudSettingsFromCVars().sampleAtmosphericLightShadowmap &&
          !render::SkyAtmosphereSampleLightShadowmapSetting());

    // 공중 원근(44.5f절 VC6a — UE 기본 1)을 끄는 CVar다.
    test::config::ConfigFixture noAerial(test::config::DevelopmentRules());
    config::ConfigContext& noAerialContext = noAerial.Context();
    REQUIRE(render::RegisterRendererSettings(noAerialContext));
    REQUIRE(noAerialContext.AddAssignment(
        config::ConfigLayer::Session, "test",
        "render.volumetric_cloud.enable_aerial_perspective_sampling", "0"));
    REQUIRE(noAerialContext.AddAssignment(config::ConfigLayer::Session, "test",
                                          "render.volumetric_cloud.apply_fog_late", "0"));
    REQUIRE(noAerialContext.AddAssignment(config::ConfigLayer::Session, "test",
                                          "render.volumetric_cloud.high_quality_aerial_perspective",
                                          "1"));
    REQUIRE(noAerialContext.AddAssignment(config::ConfigLayer::Session, "test",
                                          "render.volumetric_cloud.apply_fog_on_all_pixel", "1"));
    REQUIRE(noAerialContext.AddAssignment(
        config::ConfigLayer::Session, "test",
        "render.volumetric_cloud.soft_blending_distance_on_translucent", "2"));
    REQUIRE(noAerialContext.AddAssignment(
        config::ConfigLayer::Session, "test",
        "render.volumetric_cloud.apply_fog_late.cloud_on_translucent", "1"));
    REQUIRE(noAerialContext.AddAssignment(
        config::ConfigLayer::Session, "test",
        "render.sky_light.real_time_capture.volumetric_cloud_resolution_divider", "4"));
    REQUIRE(noAerialContext.AddAssignment(config::ConfigLayer::Session, "test",
                                          "render.sky_light.real_time_capture.shadow_from_opaque",
                                          "1"));
    REQUIRE(noAerialContext.Sync());
    REQUIRE(noAerialContext.CompleteStartup());
    const render::VolumetricCloudSettings overridden = render::VolumetricCloudSettingsFromCVars();
    CHECK(!overridden.aerialPerspectiveSampling && !overridden.applyFogLate &&
          overridden.applyFogOnAllPixel && overridden.highQualityAerialPerspective);
    CHECK(overridden.skyCaptureResolutionDivider == 4);
    CHECK(overridden.softBlendingDistanceOnTranslucentKm == 2.0f);
    CHECK(overridden.applyFogLateCloudOnTranslucent);
    CHECK(overridden.skyCaptureShadowFromOpaque);
}

// 반투명·물 정점 구름 그림자 CVar(44.5d절 VC4b3b)는 부팅 변수다: 시작 전 값을 읽고, 시작 뒤 콘솔
// 값은 받지 않는다(UE ECVF_ReadOnly).
TEST(Renderer_VolumetricCloudVertexCloudShadowCVarsAreBoot) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.support_cloud_shadow_on_forward_lit_translucent", "1"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    render::VolumetricCloudSettings cloud = render::VolumetricCloudSettingsFromCVars();
    CHECK(cloud.cloudShadowOnForwardLitTranslucent && !cloud.cloudShadowOnSingleLayerWater);
    (void)context.AddAssignment(config::ConfigLayer::Console, "console",
                                "render.water.single_layer_water.support_cloud_shadow", "1");
    (void)context.AddAssignment(config::ConfigLayer::Console, "console",
                                "render.support_cloud_shadow_on_forward_lit_translucent", "0");
    REQUIRE(context.Sync());
    cloud = render::VolumetricCloudSettingsFromCVars();
    CHECK(cloud.cloudShadowOnForwardLitTranslucent && !cloud.cloudShadowOnSingleLayerWater);
}

// VC3 볼륨 렌더 타깃 배치(44.5c절): Mode 0은 재구성 ceil(view / 2)·추적 그 1/2, 오프셋은 직전 번호
// 0에서 (0, 1)·(1, 1)·(1, 0)·(0, 0) 순환, 추적 좌표 S 4·B 2·오프셋 + 1, 1/2 깊이 Z 2·오프셋이다.
// Mode 1은 VC2 그대로(S 2·B 1, Z 1, 오프셋 0)다. 1/2 깊이의 끝 자리는 1/2 크기 − 1이다(44.5g절
// VC8e1). 방식은 3에서 자른다.
TEST(Renderer_VolumetricCloudRenderTarget) {
    const IntVec2 viewSize(199, 100);
    const float scale = render::VolumetricRenderTargetDefaultScale;
    const IntVec2 offsets[] = {IntVec2(0, 1), IntVec2(1, 1), IntVec2(1, 0), IntVec2(0, 0)};
    uint32 previous = 0;
    for (const IntVec2& offset : offsets) {
        const render::VolumetricCloudRenderTarget target =
            render::VolumetricCloudRenderTargetOf(IntVec2(), viewSize, 0, previous, scale);
        CHECK(target.mode == 0 && target.reconstructSize == IntVec2(100, 50) &&
              target.traceSize == IntVec2(50, 25));
        CHECK(target.reconstructDownsample == 2u && target.depthLast == IntVec2(99, 49) &&
              !target.fullResolutionDepth);
        CHECK(target.pixelOffset == offset);
        CHECK(CloudNear(target.traceScale.x, 4.0) && CloudNear(target.traceScale.y, 4.0));
        CHECK(CloudNear(target.traceBias.x, 2.0 * offset.x + 1.0) &&
              CloudNear(target.traceBias.y, 2.0 * offset.y + 1.0));
        CHECK(target.depthScale == 2 && target.depthBias == offset);
        previous = target.frameId;
    }

    CHECK(previous == 0);
    const render::VolumetricCloudRenderTarget half =
        render::VolumetricCloudRenderTargetOf(IntVec2(), viewSize, 1, 2, scale);
    CHECK(half.mode == 1 && half.reconstructSize == IntVec2(100, 50) &&
          half.traceSize == IntVec2(100, 50) && half.pixelOffset == IntVec2());
    CHECK(CloudNear(half.traceScale.x, 2.0) && CloudNear(half.traceBias.x, 1.0) &&
          CloudNear(half.traceBias.y, 1.0) && half.depthScale == 1 && half.depthBias == IntVec2());
    CHECK(half.depthLast == IntVec2(99, 49) && half.reconstructDownsample == 1u &&
          half.frameId == 3u);
    CHECK(render::VolumetricCloudRenderTargetMode(2) == 2 &&
          render::VolumetricCloudRenderTargetMode(3) == 3 &&
          render::VolumetricCloudRenderTargetMode(4) == 3 &&
          render::VolumetricCloudRenderTargetMode(100) == 3 &&
          render::VolumetricCloudRenderTargetMode(1) == 1);
    CHECK(render::VolumetricCloudRenderTargetReconstructs(0) &&
          !render::VolumetricCloudRenderTargetReconstructs(1) &&
          render::VolumetricCloudRenderTargetReconstructs(2) &&
          !render::VolumetricCloudRenderTargetReconstructs(3));

    // Mode 3(44.5g절 VC8e1): 재구성·추적 = view, S 1·B 0.5, 장면 깊이(배율 1, 바이어스 view 원점,
    // 끝 view 원점 + view − 1), 순환 1이다.
    const IntVec2 origin(10, 20);
    const render::VolumetricCloudRenderTarget full =
        render::VolumetricCloudRenderTargetOf(origin, viewSize, 3, 0, scale);
    CHECK(full.mode == 3 && full.reconstructSize == viewSize && full.traceSize == viewSize &&
          full.pixelOffset == IntVec2() && full.frameId == 0u);
    CHECK(CloudNear(full.traceScale.x, 1.0) && CloudNear(full.traceScale.y, 1.0) &&
          CloudNear(full.traceBias.x, 0.5) && CloudNear(full.traceBias.y, 0.5));
    CHECK(full.fullResolutionDepth && full.depthScale == 1u && full.depthBias == origin &&
          full.depthLast == IntVec2(208, 119) && full.reconstructDownsample == 1u);

    // Mode 2 Scale 1: 재구성 = view, 추적 ⌈재구성 / 4⌉, S 4·B 오프셋 + 0.5, 장면 깊이 배율
    // 4·바이어스 오프셋 + view 원점, 순환 16(UE 4 × 4 순서)이다.
    const uint32 order[] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    previous = 15;
    for (const uint32 expected : order) {
        const render::VolumetricCloudRenderTarget target =
            render::VolumetricCloudRenderTargetOf(origin, viewSize, 2, previous, scale);
        const IntVec2 offset(static_cast<int32>(expected % 4), static_cast<int32>(expected / 4));
        CHECK(target.mode == 2 && target.reconstructSize == viewSize &&
              target.traceSize == IntVec2(50, 25) && target.pixelOffset == offset);
        CHECK(CloudNear(target.traceScale.x, 4.0) && CloudNear(target.traceScale.y, 4.0) &&
              CloudNear(target.traceBias.x, offset.x + 0.5) &&
              CloudNear(target.traceBias.y, offset.y + 0.5));
        CHECK(target.fullResolutionDepth && target.depthScale == 4u &&
              target.depthBias == offset + origin && target.depthLast == IntVec2(208, 119) &&
              target.reconstructDownsample == 4u);
        previous = target.frameId;
    }

    CHECK(previous == 15u);
    // Scale 0.5: 재구성 round(view × 0.5) = 100 × 50, 추적 25 × 13, 배율 rd = view ÷ 재구성(1.99,
    // 2), 깊이 배율 round(1 ÷ 0.5) × 4 = 8이다. 직전 0이면 오프셋 (0, 2)다.
    const render::VolumetricCloudRenderTarget scaled =
        render::VolumetricCloudRenderTargetOf(IntVec2(), viewSize, 2, 0, 0.5f);
    CHECK(scaled.reconstructSize == IntVec2(100, 50) && scaled.traceSize == IntVec2(25, 13) &&
          scaled.pixelOffset == IntVec2(0, 2) && scaled.depthScale == 8u &&
          scaled.depthBias == IntVec2(0, 2));
    CHECK(CloudNear(scaled.traceScale.x, 4.0 * 1.99, 1.0e-9) &&
          CloudNear(scaled.traceScale.y, 8.0) &&
          CloudNear(scaled.traceBias.x, 0.5 * 1.99, 1.0e-9) &&
          CloudNear(scaled.traceBias.y, 2.5 * 2.0));
    // Scale 0.05는 0.1로 자른다: 재구성 20 × 10, 추적 5 × 3, 깊이 배율 40이다.
    const render::VolumetricCloudRenderTarget tiny =
        render::VolumetricCloudRenderTargetOf(IntVec2(), viewSize, 2, 0, 0.05f);
    CHECK(tiny.reconstructSize == IntVec2(20, 10) && tiny.traceSize == IntVec2(5, 3) &&
          tiny.depthScale == 40u);
    // Scale은 Mode 2만 쓴다.
    CHECK(render::VolumetricCloudRenderTargetOf(IntVec2(), viewSize, 0, 0, 0.5f).reconstructSize ==
              IntVec2(100, 50) &&
          render::VolumetricCloudRenderTargetOf(IntVec2(), viewSize, 3, 0, 0.5f).reconstructSize ==
              viewSize);

    // 상수: 크기·좌표·재구성 칸이 실린다.
    render::VolumetricCloudSettings settings;
    settings.minDistanceKmToEnableReprojection = 2.5f;
    settings.reprojectionBoxConstraint = true;
    render::VolumetricCloudReconstructInputs inputs;
    inputs.historyValid = true;
    inputs.preExposureCorrection = 0.5f;
    inputs.jitter = true;
    inputs.clipToPrevClip = Mat4d::Translation(Vec3d(0.25, 0.0, 0.0));
    inputs.clipToTranslatedWorld = Mat4d::Translation(Vec3d(0.0, 0.5, 0.0));
    const render::VolumetricCloudRenderTarget target =
        render::VolumetricCloudRenderTargetOf(IntVec2(), viewSize, 0, 0, scale);
    render::VolumetricCloudConstants constants;
    render::ApplyVolumetricCloudRenderTarget(constants, target, settings, inputs);
    CHECK(CloudNear(constants.cloudTraceSize.x, 50.0) &&
          CloudNear(constants.cloudReconstructSize.y, 50.0) &&
          CloudNear(constants.cloudReconstructSize.z, 0.01, 1.0e-9));
    CHECK(CloudNear(constants.cloudTraceMap.x, 4.0) && CloudNear(constants.cloudTraceMap.z, 1.0) &&
          CloudNear(constants.cloudTraceMap.w, 3.0));
    CHECK(constants.cloudTraceDepthMap.x == 2 && constants.cloudTraceDepthMap.y == 0 &&
          constants.cloudTraceDepthMap.z == 1 && constants.cloudTraceDepthMap.w == 1);
    // 배치 칸(44.5g절 VC8e1): (깊이 끝 x, y, 재구성 → 추적 배수, 0)이다.
    CHECK(constants.cloudTraceLayout.x == 99 && constants.cloudTraceLayout.y == 49 &&
          constants.cloudTraceLayout.z == 2 && constants.cloudTraceLayout.w == 0);
    render::VolumetricCloudConstants fullConstants;
    render::ApplyVolumetricCloudRenderTarget(fullConstants, full, settings, inputs);
    CHECK(fullConstants.cloudTraceLayout.x == 208 && fullConstants.cloudTraceLayout.y == 119 &&
          fullConstants.cloudTraceLayout.z == 1 && fullConstants.cloudTraceDepthMap.y == 10 &&
          fullConstants.cloudTraceDepthMap.z == 20);
    CHECK(constants.cloudReconstructControl.x == 0 && constants.cloudReconstructControl.y == 1 &&
          constants.cloudReconstructControl.z == 1 && constants.cloudReconstructControl.w == 1);
    CHECK(CloudNear(constants.cloudReconstructHistory.x, 0.5) &&
          CloudNear(constants.cloudReconstructHistory.y, 2.5) &&
          CloudNear(constants.cloudReconstructHistory.z, 5.0));
    // disocclusion 끄는 거리는 0 아래면 0이다(UE GetMinimumDistanceKmToDisableDisoclusion).
    settings.minDistanceKmToDisableDisocclusion = -1.0f;
    render::ApplyVolumetricCloudRenderTarget(constants, target, settings, inputs);
    CHECK(CloudNear(constants.cloudReconstructHistory.z, 0.0));
    CHECK(CloudNear(constants.cloudClipToPrevClip.m[3][0], 0.25) &&
          CloudNear(constants.cloudClipToTranslatedWorld.m[3][1], 0.5));
}

// 바람 재투영(44.5g절 VC8c 11): 카메라와 구름이 함께 움직여도, 지금 구름이 있는 점의 화면 자리는 그
// 구름이 직전에 있던 점(바람만큼 뒤)의 직전 화면 자리로 간다. 바람이 없으면 행렬이 그대로다.
TEST(Renderer_VolumetricCloudWindReprojection) {
    // 화면 = 회전 없는 배율 행렬이다: 직전 카메라는 (−30, 0, 0)만큼 뒤에 있었다.
    const Mat4d toClip = Mat4d::Scale(Vec3d(0.01, 0.02, 0.005));
    const Mat4d fromClip = Mat4d::Scale(Vec3d(100.0, 50.0, 200.0));
    const Vec3d cameraTravel(30.0, 0.0, 0.0);
    const Mat4d clipToPrevClip = fromClip * Mat4d::Translation(cameraTravel) * toClip;
    CHECK(render::VolumetricCloudClipToPrevClip(clipToPrevClip, fromClip, toClip, Vec3d()) ==
          clipToPrevClip);

    const Vec3d travel(-300.0, 40.0, 8.0);
    const Vec3d point(500.0, -120.0, 60.0);
    const Vec3d now = toClip.TransformPoint(point);
    const Vec3d expected = toClip.TransformPoint(point - travel + cameraTravel);
    const Vec3d moved =
        render::VolumetricCloudClipToPrevClip(clipToPrevClip, fromClip, toClip, travel)
            .TransformPoint(now);
    CHECK(CloudNear(moved.x, expected.x, 1.0e-9) && CloudNear(moved.y, expected.y, 1.0e-9) &&
          CloudNear(moved.z, expected.z, 1.0e-9));
    CHECK(!CloudNear(clipToPrevClip.TransformPoint(now).x, expected.x, 1.0));
}

// 재구성의 네 프레임 순환에서 history 옮기기(44.5g절 VC8c 17)만 돌린다: 구름은 어디나 0이고
// history에 무늬가 있을 때, cycles 순환 뒤 무늬의 가장 큰 값이다. 추적 텍셀은 2 × 2 픽셀이고 자리가
// 프레임마다 바뀐다. sampleWeight는 추적한 자리가 새 표본을 섞는 몫(먼 구름 1, 가까운 구름
// 0.3)이다.
enum class CloudHistoryPattern : uint8 {
    // 네 픽셀 간격의 세로줄이다(화면에서는 8픽셀).
    Stripes,
    // 네 추적 자리 가운데 하나만 어긋났다.
    TracePhase
};

double CloudShiftedHistory(CloudHistoryPattern pattern, double share, double sampleWeight,
                           uint32 cycles) noexcept {
    constexpr int32 Extent = 16;
    constexpr int32 Offsets[4][2] = {{0, 0}, {1, 1}, {1, 0}, {0, 1}};
    double history[Extent][Extent] = {};
    for (int32 y = 0; y < Extent; ++y) {
        for (int32 x = 0; x < Extent; ++x) {
            const bool stripe = x % 4 < 2;
            const bool phase = x % 2 == 0 && y % 2 == 0;
            history[y][x] = pattern == CloudHistoryPattern::Stripes ? (stripe ? 1.0 : -1.0) : phase;
        }
    }

    for (uint32 frame = 0; frame < cycles * 4; ++frame) {
        const int32 offsetX = Offsets[frame % 4][0];
        const int32 offsetY = Offsets[frame % 4][1];
        double next[Extent][Extent] = {};
        for (int32 y = 0; y < Extent; ++y) {
            for (int32 x = 0; x < Extent; ++x) {
                const double fromX = (x % 2 - offsetX) * 0.5;
                const double fromY = (y % 2 - offsetY) * 0.5;
                double sum = 0.0;
                double total = 0.0;
                for (int32 neighborY = -1; neighborY <= 1; ++neighborY) {
                    for (int32 neighborX = -1; neighborX <= 1; ++neighborX) {
                        const double toX = neighborX - fromX;
                        const double toY = neighborY - fromY;
                        const double weight = platform::PlatformMath::Exp(
                            -VOLUMETRIC_CLOUD_RECONSTRUCT_SHIFT_FALLOFF * (toX * toX + toY * toY));
                        const int32 readX = ((x / 2 + neighborX) * 2 + offsetX + Extent) % Extent;
                        const int32 readY = ((y / 2 + neighborY) * 2 + offsetY + Extent) % Extent;
                        sum -= history[readY][readX] * weight;
                        total += weight;
                    }
                }

                const bool traced = fromX == 0.0 && fromY == 0.0;
                next[y][x] =
                    (history[y][x] + share * sum / total) * (traced ? 1.0 - sampleWeight : 1.0);
            }
        }

        for (int32 y = 0; y < Extent; ++y) {
            for (int32 x = 0; x < Extent; ++x) {
                history[y][x] = next[y][x];
            }
        }
    }

    double largest = 0.0;
    for (const auto& row : history) {
        for (const double value : row) {
            largest = math::Max(largest, math::Abs(value));
        }
    }

    return largest;
}

// 먼 구름의 history 옮기기는 어떤 무늬도 남기지 않는다(44.5g절 VC8c 17). 같은 계산이 고치기 전의 두
// 결함도 알아본다: 가까운 구름(새 표본 0.3)에서 몫 1은 8픽셀 간격의 세로줄을 키웠고, 먼 구름에서 몫
// 1은 추적 자리 사이의 어긋남을 없애지 못했다.
TEST(Renderer_VolumetricCloudHistoryShiftSettles) {
    constexpr uint32 Cycles = 30;
    constexpr double Share = VOLUMETRIC_CLOUD_RECONSTRUCT_SHIFT_SHARE;
    CHECK(CloudShiftedHistory(CloudHistoryPattern::Stripes, Share, 1.0, Cycles) < 0.01);
    CHECK(CloudShiftedHistory(CloudHistoryPattern::TracePhase, Share, 1.0, Cycles) < 0.01);
    CHECK(CloudShiftedHistory(CloudHistoryPattern::Stripes, 1.0, 0.3, Cycles) > 10.0);
    CHECK(CloudShiftedHistory(CloudHistoryPattern::TracePhase, 1.0, 1.0, Cycles) > 0.5);
}

// 추적 자리 하나가 firstFrame부터 stride 프레임마다 만나는 잡음 32개의 평균이 0.5에서 가장 멀 때의
// 거리다. 잡음 표의 값 256가지와 순환의 네 자리를 모두 본다.
double CloudTraceNoiseBias(uint32 firstFrame, uint32 stride) noexcept {
    constexpr uint32 Visits = 32;
    double worst = 0.0;
    for (uint32 value = 0; value < 256; ++value) {
        for (uint32 phase = 0; phase < 4; ++phase) {
            double sum = 0.0;
            for (uint32 visit = 0; visit < Visits; ++visit) {
                const uint32 frame = firstFrame + visit * stride + phase;
                const double moved = (value + 0.5) / 256.0 +
                                     ((frame * VOLUMETRIC_CLOUD_TRACE_NOISE_STEP) >> 16) / 65536.0;
                sum += moved < 1.0 ? moved : moved - 1.0;
            }

            worst = math::Max(worst, math::Abs(sum / Visits - 0.5));
        }
    }

    return worst;
}

// 재구성처럼 한 자리를 네 프레임마다 추적해도, 매 프레임 추적해도 잡음의 치우침이 남지
// 않는다(44.5g절 VC8c 18). 전에는 네 프레임마다 두 값만 만나 가까운 구름에 점무늬가 남았다. 하루
// 넘게 켜 둔 프레임 번호와 번호가 2^32를 넘어 되돌아가는 자리에서도 같다.
TEST(Renderer_VolumetricCloudTraceNoiseLeavesNoBias) {
    for (const uint32 firstFrame : {0u, 5000000u, 0xFFFFFFC0u}) {
        CHECK(CloudTraceNoiseBias(firstFrame, 4) < 0.05);
        CHECK(CloudTraceNoiseBias(firstFrame, 1) < 0.05);
    }
}

// VC2 상수(44.5b절): 층 중심은 카메라 기준 km, 거리 cm, 표본 수 최대 96, 그림자 표본 10·거리 15 km,
// 바닥 가시성 1 − 가림, 추적 크기는 view의 1/2 올림이다.
TEST(Renderer_VolumetricCloudConstants) {
    render::RenderVolumetricCloudDesc cloud = DefaultCloud();
    render::VolumetricCloudSettings settings;
    render::VolumetricCloudViewInputs view;
    view.cameraLocationCm = Vec3d(0.0, 0.0, 1.0 * CloudKm);
    view.lights[0] = render::VolumetricCloudLight{Vec3d(0.0, 0.0, 1.0), Vec3d(2.0, 3.0, 4.0),
                                                  Vec3d(2.0, 3.0, 4.0), true};
    view.traceSize = render::VolumetricCloudTraceSize(IntVec2(199, 100));
    CHECK(view.traceSize.x == 100 && view.traceSize.y == 50);
    // 원근 view는 투영 칸이 0이다(44.5f절 VC6e). 직교 view는 (1, 먼 평면 cm)이다.
    view.orthoFarPlaneCm = 5000.0;
    const render::VolumetricCloudConstants constants = render::ComputeVolumetricCloudConstants(
        cloud, render::RenderSkyAtmosphereDesc{}, settings, view);
    CHECK(constants.cloudProjection.x == 0.0f && constants.cloudProjection.y == 0.0f);
    render::VolumetricCloudViewInputs orthographicView = view;
    orthographicView.orthographic = true;
    const render::VolumetricCloudConstants orthographic = render::ComputeVolumetricCloudConstants(
        cloud, render::RenderSkyAtmosphereDesc{}, settings, orthographicView);
    CHECK(orthographic.cloudProjection.x == 1.0f && orthographic.cloudProjection.y == 5000.0f);
    CHECK(orthographic.cloudProjection.z == 0.0f && orthographic.cloudProjection.w == 0.0f);
    // 빈 공간 건너뛰기 칸(44.5h절 VC7a — 기본 slice 625 m, bias 0, 모서리 켬)이다.
    CHECK(CloudNear(constants.cloudEmptySpaceSkipping.x, 62500.0, 1.0e-2) &&
          constants.cloudEmptySpaceSkipping.y == 0.0f &&
          constants.cloudEmptySpaceSkipping.z == 1.0f &&
          constants.cloudEmptySpaceSkipping.w == 800.0f);
    // 가까운 매질의 간격(44.5g절 VC8c 21 — 기본 8 m)은 반사와 하늘빛 capture view에서 0이다.
    render::VolumetricCloudViewInputs reflectionView = view;
    reflectionView.reflection = true;
    CHECK(render::ComputeVolumetricCloudConstants(cloud, render::RenderSkyAtmosphereDesc{},
                                                  settings, reflectionView)
              .cloudEmptySpaceSkipping.w == 0.0f);
    // 가려진 표본의 그림자 표본을 줄이는 몫(44.5g절 14항)은 기본 0이고 0–1로 자른다.
    CHECK(constants.cloudGroundAlbedo.w == 0.0f);
    render::VolumetricCloudSettings reduced = settings;
    reduced.shadowOccludedSampleReduction = 1.5f;
    CHECK(render::ComputeVolumetricCloudConstants(cloud, render::RenderSkyAtmosphereDesc{}, reduced,
                                                  view)
              .cloudGroundAlbedo.w == 1.0f);
    // 추적 출력 w는 local 광원 그림자 표본 수다(44.5h절 VC7b — 기본 12).
    CHECK(constants.cloudTraceOutput.x == 0.0f && constants.cloudTraceOutput.w == 12.0f);
    CHECK(CloudNear(constants.cloudLayerCenterKm.z, -6361.0, 1.0e-3) &&
          CloudNear(constants.cloudLayerCenterKm.w, 6360.0, 1.0e-3));
    CHECK(CloudNear(constants.cloudLayerRadiiKm.x, 6365.0, 1.0e-3) &&
          CloudNear(constants.cloudLayerRadiiKm.y, 6375.0, 1.0e-3));
    CHECK(CloudNear(constants.cloudLayerRadiiKm.z, 350.0 * CloudKm, 1.0));
    CHECK(CloudNear(constants.cloudTracing.x, 50.0 * CloudKm, 1.0) &&
          CloudNear(constants.cloudTracing.y, 96.0));
    CHECK(CloudNearRelative(constants.cloudTracing.z, 1.0 / (15.0 * CloudKm), 1.0e-6));
    CHECK(CloudNear(constants.cloudTracing.w, 0.005, 1.0e-7));
    CHECK(CloudNear(constants.cloudShadow.x, 15.0 * CloudKm, 1.0) &&
          CloudNear(constants.cloudShadow.y, 10.0) && CloudNear(constants.cloudShadow.z, 0.5) &&
          constants.cloudShadow.w == 0.0f);
    CHECK(constants.cloudControl.x == 0 && constants.cloudControl.y == 2 &&
          constants.cloudControl.z == render::VolumetricCloudDefaultSampleClampCount &&
          constants.cloudControl.w == 1);
    CHECK(constants.cloudLight0Direction.w == 1.0f && constants.cloudLight1Direction.w == 0.0f);
    CHECK(constants.cloudLight0Illuminance.z == 4.0f &&
          constants.cloudDistantSkyLuminance.w == 1.0f);
    // 공중 원근 마커(44.5f절 VC6a)는 설정을 따른다.
    CHECK(constants.cloudAerialPerspective.x == 1.0f && constants.cloudAerialPerspective.y == 0.0f);
    render::VolumetricCloudSettings noAerial;
    noAerial.aerialPerspectiveSampling = false;
    CHECK(render::ComputeVolumetricCloudConstants(cloud, render::RenderSkyAtmosphereDesc{},
                                                  noAerial, view)
              .cloudAerialPerspective.x == 0.0f);
    // Mie·Rayleigh 분리(44.5f절 VC6a2): 시작 거리가 0이면 끔, Mie 시작 5 km면 켬이고 fade 역수는 1
    // cm 하한(fade 0 → 1e5/km), 구름 CVar를 끄면 끔이다.
    CHECK(!render::VolumetricCloudWantsSeparatedAerialPerspective(cloud, settings));
    render::RenderVolumetricCloudDesc separated = cloud;
    separated.aerialPerspectiveMieScatteringStartDistanceKm = 5.0f;
    separated.aerialPerspectiveRayleighScatteringFadeDistanceKm = 2.0f;
    CHECK(render::VolumetricCloudWantsSeparatedAerialPerspective(separated, settings));
    const render::VolumetricCloudConstants split = render::ComputeVolumetricCloudConstants(
        separated, render::RenderSkyAtmosphereDesc{}, settings, view);
    CHECK(split.cloudAerialPerspective.y == 0.0f);
    CHECK(CloudNear(render::VolumetricCloudAerialPerspectiveFadeInverse(4.0f), 0.25, 1.0e-12));
    CHECK(split.cloudAerialPerspectiveDistances.x == 0.0f &&
          CloudNear(split.cloudAerialPerspectiveDistances.y, 0.5, 1.0e-7) &&
          split.cloudAerialPerspectiveDistances.z == 5.0f &&
          CloudNearRelative(split.cloudAerialPerspectiveDistances.w, 1.0e5, 1.0e-6));
    render::VolumetricCloudSettings cloudsOff;
    cloudsOff.enabled = false;
    CHECK(!render::VolumetricCloudWantsSeparatedAerialPerspective(separated, cloudsOff));
    // 구름 안개(44.5f절 VC6b — UE :742–752·:2377–2388): 기본(늦게 켬)은 Mode 0이면 추적 안 둘
    // 끔·합성 켬(안개 pass가 있을 때), Mode 1이면 추적 안 height fog 1·볼륨 안개(그릴 때)·합성 끔,
    // 모든 픽셀이면 height fog 2다. height fog가 없으면 추적 안 height fog 0, 안개 pass가 없으면
    // 합성 끔이다.
    render::VolumetricCloudConstants fogged = constants;
    CHECK(fogged.cloudFog.x == 0.0f && fogged.cloudFog.y == 0.0f && fogged.cloudFog.z == 0.0f);
    render::ApplyVolumetricCloudFog(fogged, settings, true, true, true, 0u);
    CHECK(fogged.cloudFog.x == 0.0f && fogged.cloudFog.y == 0.0f && fogged.cloudFog.z == 1.0f);
    render::ApplyVolumetricCloudFog(fogged, settings, true, true, true, 1u);
    CHECK(fogged.cloudFog.x == 1.0f && fogged.cloudFog.y == 1.0f && fogged.cloudFog.z == 0.0f);
    render::ApplyVolumetricCloudFog(fogged, settings, true, true, false, 1u);
    CHECK(fogged.cloudFog.x == 1.0f && fogged.cloudFog.y == 0.0f);
    // 늦은 안개는 재구성하는 방식(Mode 0·2)만이다(44.5g절 VC8e1 — UE :387).
    render::ApplyVolumetricCloudFog(fogged, settings, true, true, true, 2u);
    CHECK(fogged.cloudFog.x == 0.0f && fogged.cloudFog.y == 0.0f && fogged.cloudFog.z == 1.0f);
    render::ApplyVolumetricCloudFog(fogged, settings, true, true, true, 3u);
    CHECK(fogged.cloudFog.x == 1.0f && fogged.cloudFog.y == 1.0f && fogged.cloudFog.z == 0.0f);
    CHECK(render::VolumetricCloudAppliesFogLate(true, 0) &&
          render::VolumetricCloudAppliesFogLate(true, 2) &&
          !render::VolumetricCloudAppliesFogLate(true, 1) &&
          !render::VolumetricCloudAppliesFogLate(true, 3) &&
          !render::VolumetricCloudAppliesFogLate(false, 0));
    render::VolumetricCloudSettings fogInTrace = settings;
    fogInTrace.applyFogLate = false;
    fogInTrace.applyFogOnAllPixel = true;
    render::ApplyVolumetricCloudFog(fogged, fogInTrace, true, true, true, 0u);
    CHECK(fogged.cloudFog.x == 2.0f && fogged.cloudFog.y == 1.0f && fogged.cloudFog.z == 0.0f);
    render::ApplyVolumetricCloudFog(fogged, fogInTrace, false, true, false, 1u);
    CHECK(fogged.cloudFog.x == 0.0f && fogged.cloudFog.y == 0.0f && fogged.cloudFog.z == 0.0f);
    render::ApplyVolumetricCloudFog(fogged, settings, false, false, false, 0u);
    CHECK(fogged.cloudFog.z == 0.0f);
    // 고품질 공중 원근(44.5f절 VC6h1 — UE :2765–2770): 공중 원근 표본·대기·CVar가 모두 켜지고
    // capture view가 아닐 때만 쓴다. 쓰면 추적 AP·추적 안 안개 칸이 0이고 늦은 칸은 그대로다.
    render::VolumetricCloudSettings highQuality = settings;
    CHECK(!render::VolumetricCloudUsesHighQualityAerialPerspective(highQuality, true, false));
    highQuality.highQualityAerialPerspective = true;
    CHECK(render::VolumetricCloudUsesHighQualityAerialPerspective(highQuality, true, false));
    CHECK(!render::VolumetricCloudUsesHighQualityAerialPerspective(highQuality, false, false));
    CHECK(!render::VolumetricCloudUsesHighQualityAerialPerspective(highQuality, true, true));
    highQuality.aerialPerspectiveSampling = false;
    CHECK(!render::VolumetricCloudUsesHighQualityAerialPerspective(highQuality, true, false));
    render::VolumetricCloudConstants highQualityConstants = constants;
    CHECK(highQualityConstants.cloudHighQuality.x == 0.0f);
    highQualityConstants.cloudAerialPerspective.x = 1.0f;
    highQualityConstants.cloudFog.x = 1.0f;
    highQualityConstants.cloudFog.y = 1.0f;
    highQualityConstants.cloudFog.z = 1.0f;
    render::ApplyVolumetricCloudHighQualityAerialPerspective(highQualityConstants, true);
    CHECK(highQualityConstants.cloudAerialPerspective.x == 0.0f &&
          highQualityConstants.cloudFog.x == 0.0f && highQualityConstants.cloudFog.y == 0.0f &&
          highQualityConstants.cloudFog.z == 1.0f);
    CHECK(highQualityConstants.cloudHighQuality.x == 1.0f &&
          highQualityConstants.cloudHighQuality.y == 1.0f &&
          highQualityConstants.cloudHighQuality.z == 0.0f);
    render::ApplyVolumetricCloudHighQualityAerialPerspective(highQualityConstants, false);
    CHECK(highQualityConstants.cloudHighQuality.y == 0.0f);
    CHECK(CloudNear(constants.cloudTraceSize.x, 100.0) &&
          CloudNear(constants.cloudTraceSize.w, 1.0 / 50.0, 1.0e-9));
    // 그림자 배율 100이면 그림자 view 최대 80이다.
    cloud.shadowViewSampleCountScale = 100.0f;
    CHECK(CloudNear(render::VolumetricCloudShadowSampleCount(settings, cloud, false), 80.0));
    // 반사 view(44.5f절 VC6c2)는 그림자 반사 배율 × 10을 반사 최대 24로 자르고, 배율 0이면 2다.
    cloud.shadowReflectionViewSampleCountScale = 100.0f;
    CHECK(CloudNear(render::VolumetricCloudShadowSampleCount(settings, cloud, true), 24.0));
    cloud.shadowReflectionViewSampleCountScale = 1.5f;
    CHECK(CloudNear(render::VolumetricCloudShadowSampleCount(settings, cloud, true), 15.0));
    cloud.shadowReflectionViewSampleCountScale = 0.0f;
    CHECK(CloudNear(render::VolumetricCloudShadowSampleCount(settings, cloud, true), 2.0));
    // 반사 view 상수는 반사 시야·그림자 표본 수를 싣는다.
    cloud.shadowReflectionViewSampleCountScale = 1.0f;
    cloud.reflectionViewSampleCountScale = 0.5f;
    render::VolumetricCloudViewInputs reflectionView;
    reflectionView.traceSize = IntVec2(64, 64);
    reflectionView.reflection = true;
    const render::VolumetricCloudConstants reflected = render::ComputeVolumetricCloudConstants(
        cloud, render::RenderSkyAtmosphereDesc{}, settings, reflectionView);
    CHECK(CloudNear(reflected.cloudTracing.y, 48.0) && CloudNear(reflected.cloudShadow.y, 10.0));
}

// 직접 배치(44.5f절 VC6c2 — 반사·sky capture view): 추적 크기 = view 크기, 배율 1·치우침 0.5, 깊이
// 배율 1·오프셋 view 원점(44.5g절 VC8e1), 재구성 없음(방식 1 — 안개 추적 안), jitter 끔이면 깊이 칸
// w 0이다.
TEST(Renderer_VolumetricCloudDirectTarget) {
    const render::VolumetricCloudRenderTarget target =
        render::VolumetricCloudDirectTargetOf(IntVec2(), IntVec2(128, 96));
    CHECK(target.direct && target.mode == 1u);
    CHECK(target.traceSize == IntVec2(128, 96) && target.reconstructSize == IntVec2(128, 96));
    CHECK(CloudNear(target.traceScale.x, 1.0) && CloudNear(target.traceBias.y, 0.5));
    CHECK(target.depthScale == 1u && target.depthBias == IntVec2() &&
          target.pixelOffset == IntVec2());
    CHECK(target.fullResolutionDepth && target.depthLast == IntVec2(127, 95));
    // view 원점이 0이 아닌 view는 장면 깊이를 원점부터 읽는다.
    const render::VolumetricCloudRenderTarget offsetView =
        render::VolumetricCloudDirectTargetOf(IntVec2(8, 4), IntVec2(128, 96));
    CHECK(offsetView.depthBias == IntVec2(8, 4) && offsetView.depthLast == IntVec2(135, 99) &&
          offsetView.traceSize == IntVec2(128, 96));
    render::VolumetricCloudSettings settings;
    render::VolumetricCloudReconstructInputs inputs;
    inputs.jitter = false;
    render::VolumetricCloudConstants constants;
    render::ApplyVolumetricCloudRenderTarget(constants, target, settings, inputs);
    CHECK(constants.cloudTraceDepthMap.x == 1 && constants.cloudTraceDepthMap.y == 0 &&
          constants.cloudTraceDepthMap.w == 0);
    CHECK(CloudNear(constants.cloudTraceMap.z, 0.5) &&
          CloudNear(constants.cloudTraceSize.x, 128.0));
    // 늦은 안개 설정이 켜져도 추적 안 안개다.
    settings.applyFogLate = true;
    render::ApplyVolumetricCloudFog(constants, settings, true, true, false, target.mode);
    CHECK(constants.cloudFog.x == 1.0f && constants.cloudFog.z == 0.0f);
}

// 층 참조(44.5b절): 위로 보는 광선이 두께 1 km·σt 0.001/m 층을 지나면 투과율 e^(−1), 발광만이면
// E(1 − e^(−1))/σt, 먼 sky만이면(바닥 가시성 1) S·albedo·(1 − e^(−1))다. 층과 만나지 않으면 기본
// 출력, 깊이가 층 앞이면 (깊이, 깊이) km다.
TEST(Renderer_VolumetricCloudLayerReference) {
    render::RenderVolumetricCloudDesc cloud = DefaultCloud();
    cloud.layerBottomAltitudeKm = 1.0f;
    cloud.layerHeightKm = 1.0f;
    render::VolumetricCloudLayerReferenceInput input;
    input.layer = render::VolumetricCloudLayerOf(cloud, render::RenderSkyAtmosphereDesc{});
    input.cameraKm = Vec3d();
    input.direction = Vec3d(0.0, 0.0, 1.0);
    input.depthCm = 1.0e12;
    input.sampleCountMax = 768.0;
    input.settings.sampleMinCount = 768;
    input.shadowSampleCount = 10.0;
    input.shadowTracingDistanceCm = 15.0 * CloudKm;
    input.extinction = Vec3d(0.001, 0.001, 0.001);
    input.albedo = Vec3d(0.5, 0.5, 0.5);
    input.emissive = Vec3d(0.003, 0.003, 0.003);
    const double inverseE = platform::PlatformMath::Exp(-1.0);
    render::VolumetricCloudLayerReferenceResult result =
        render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(CloudNearRelative(result.color.w, inverseE, 1.0e-9));
    CHECK(CloudNearRelative(result.color.x, 0.003 * (1.0 - inverseE) / 0.001, 1.0e-6));
    // 앞 깊이는 층 안(1–2 km), 깊이 버퍼 거리는 65504 km에서 자른다.
    CHECK(result.depthKm.x > 1.0 && result.depthKm.x < 2.0 && CloudNear(result.depthKm.y, 65504.0));

    // 음수 소멸·발광은 0으로 자른다(UE [0, 65000]) — 휘도 0, 투과율은 안전 소멸(1e-6/m)만 1 km 지나
    // 1보다 조금 작다(자르지 않으면 1을 넘는다).
    input.extinction = Vec3d(-0.001, -0.001, -0.001);
    input.emissive = Vec3d(-0.003, -0.003, -0.003);
    result = render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(result.color.x == 0.0 && result.color.y == 0.0 && result.color.z == 0.0);
    CHECK(result.color.w > 0.99 && result.color.w < 1.0);
    input.extinction = Vec3d(0.001, 0.001, 0.001);

    // jitter(44.5c절): 첫 표본 위치가 옮겨 가면 앞 깊이(tAP)도 같은 쪽으로 옮겨 간다(0은 첫 표본이
    // 층 경계에 놓여 층 밖으로 건너뛰므로 0.1에서 본다).
    {
        render::VolumetricCloudLayerReferenceInput early = input;
        early.jitter = 0.1;
        render::VolumetricCloudLayerReferenceInput late = input;
        late.jitter = 0.99;
        const double earlyKm = render::EvaluateVolumetricCloudLayerReference(early).depthKm.x;
        const double middleKm = render::EvaluateVolumetricCloudLayerReference(input).depthKm.x;
        const double lateKm = render::EvaluateVolumetricCloudLayerReference(late).depthKm.x;
        CHECK(earlyKm < middleKm && middleKm < lateKm);
    }

    input.emissive = Vec3d();
    input.distantSkyLuminance = Vec3d(1.0, 1.0, 1.0);
    input.skyLightBottomVisibility = 1.0;
    result = render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(CloudNearRelative(result.color.x, 0.5 * (1.0 - inverseE), 1.0e-6));

    // 층과 만나지 않으면 (0, 0, 0, 1)·(65504, 65504)다.
    input.cameraKm = Vec3d(0.0, 0.0, 20000.0);
    input.direction = Vec3d(1.0, 0.0, 0.0);
    result = render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(result.color.w == 1.0 && result.color.x == 0.0 && CloudNear(result.depthKm.x, 65504.0));

    // 깊이가 층 앞(0.5 km)이면 그리지 않고 깊이 출력은 (0.5, 0.5) km다.
    input.cameraKm = Vec3d();
    input.direction = Vec3d(0.0, 0.0, 1.0);
    input.depthCm = 0.5 * CloudKm;
    result = render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(result.color.w == 1.0 && CloudNear(result.depthKm.x, 0.5, 1.0e-9) &&
          CloudNear(result.depthKm.y, 0.5, 1.0e-9));
}

// 광원 투과율 방식(44.5d절 VC4b): 위에서 비추는 광원 하나만 있으면(발광·sky 없음) 휘도는 광원
// 투과율에 비례한다. None은 투과율 1이라 RayMarch보다 밝고, ShadowMap 광학 깊이 0은 None과 같고 1은
// None × e^(−1)이다. 콜백은 광원 0·광선 위 층 안 위치만 받는다. 콜백 없는 ShadowMap은 NaN이다. 항
// 투과율은 exp(−OD × f^o)다(항 2는 f²).
TEST(Renderer_VolumetricCloudLayerReferenceLightTransmittance) {
    render::RenderVolumetricCloudDesc cloud = DefaultCloud();
    cloud.layerBottomAltitudeKm = 1.0f;
    cloud.layerHeightKm = 1.0f;
    render::VolumetricCloudLayerReferenceInput input;
    input.layer = render::VolumetricCloudLayerOf(cloud, render::RenderSkyAtmosphereDesc{});
    input.cameraKm = Vec3d();
    input.direction = Vec3d(0.0, 0.0, 1.0);
    input.depthCm = 1.0e12;
    input.sampleCountMax = 64.0;
    input.settings.sampleMinCount = 64;
    input.shadowSampleCount = 10.0;
    input.shadowTracingDistanceCm = 15.0 * CloudKm;
    input.extinction = Vec3d(0.001, 0.001, 0.001);
    input.albedo = Vec3d(0.5, 0.5, 0.5);
    input.lights[0].toLight = Vec3d(0.0, 0.0, 1.0);
    input.lights[0].illuminance = Vec3d(1.0, 1.0, 1.0);
    input.lights[0].enabled = true;
    const render::VolumetricCloudLayerReferenceResult rayMarch =
        render::EvaluateVolumetricCloudLayerReference(input);
    input.lightTransmittance = render::VolumetricCloudLightTransmittance::None;
    const render::VolumetricCloudLayerReferenceResult none =
        render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(none.color.x > rayMarch.color.x && rayMarch.color.x > 0.0);
    CHECK(none.color.w == rayMarch.color.w);

    CloudShadowProbe probe;
    probe.direction = input.direction;
    probe.minCm = 1.0 * CloudKm;
    probe.maxCm = 2.0 * CloudKm;
    input.lightTransmittance = render::VolumetricCloudLightTransmittance::ShadowMap;
    input.shadowOpticalDepth = &CloudShadowProbeDepth;
    input.shadowContext = &probe;
    render::VolumetricCloudLayerReferenceResult mapped =
        render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(mapped.color.x == none.color.x && mapped.color.w == none.color.w);
    probe.opticalDepth = 1.0;
    mapped = render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(CloudNearRelative(mapped.color.x, none.color.x * platform::PlatformMath::Exp(-1.0),
                            1.0e-9));
    CHECK(mapped.color.w == none.color.w);

    input.shadowOpticalDepth = nullptr;
    mapped = render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(platform::PlatformMath::IsNaN(mapped.color.x) &&
          platform::PlatformMath::IsNaN(mapped.color.w));

    CHECK(CloudNear(render::VolumetricCloudShadowMapOctaveTransmittance(2.0, 0.5, 0),
                    platform::PlatformMath::Exp(-2.0), 1.0e-15));
    CHECK(CloudNear(render::VolumetricCloudShadowMapOctaveTransmittance(2.0, 0.5, 1),
                    platform::PlatformMath::Exp(-1.0), 1.0e-15));
    CHECK(CloudNear(render::VolumetricCloudShadowMapOctaveTransmittance(2.0, 0.5, 2),
                    platform::PlatformMath::Exp(-0.5), 1.0e-15));
}

// 불투명 그림자(44.5d절 VC4b2): 가시도 1이면 콜백 없음과 byte 같고, 0이면 광원 0 조도가 0인 참조와
// 같다(광원 1은 그대로 — 광원 0만 곱한다). 투과율은 바뀌지 않는다. 콜백은 산란 있는 층 안
// 표본에서만 부른다(층과 만나지 않는 광선은 0번).
TEST(Renderer_VolumetricCloudLayerReferenceOpaqueShadow) {
    render::RenderVolumetricCloudDesc cloud = DefaultCloud();
    cloud.layerBottomAltitudeKm = 1.0f;
    cloud.layerHeightKm = 1.0f;
    render::VolumetricCloudLayerReferenceInput input;
    input.layer = render::VolumetricCloudLayerOf(cloud, render::RenderSkyAtmosphereDesc{});
    input.cameraKm = Vec3d();
    input.direction = Vec3d(0.0, 0.0, 1.0);
    input.depthCm = 1.0e12;
    input.sampleCountMax = 64.0;
    input.settings.sampleMinCount = 64;
    input.shadowSampleCount = 10.0;
    input.shadowTracingDistanceCm = 15.0 * CloudKm;
    input.extinction = Vec3d(0.001, 0.001, 0.001);
    input.albedo = Vec3d(0.5, 0.5, 0.5);
    input.advanced = true;
    input.octaveCount = 2;
    input.multiScatteringScattering = 0.5;
    input.multiScatteringExtinction = 0.5;
    input.multiScatteringPhase = 0.5;
    input.lights[0].toLight = Vec3d(0.0, 0.0, 1.0);
    input.lights[0].illuminance = Vec3d(1.0, 1.0, 1.0);
    input.lights[0].enabled = true;
    input.lights[1].toLight = Vec3d(0.6, 0.0, 0.8);
    input.lights[1].illuminance = Vec3d(0.5, 0.5, 0.5);
    input.lights[1].enabled = true;
    const render::VolumetricCloudLayerReferenceResult plain =
        render::EvaluateVolumetricCloudLayerReference(input);

    CloudOpaqueProbe probe;
    input.opaqueShadow = &CloudOpaqueProbeVisibility;
    input.opaqueShadowContext = &probe;
    const render::VolumetricCloudLayerReferenceResult lit =
        render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(lit.color.x == plain.color.x && lit.color.y == plain.color.y &&
          lit.color.z == plain.color.z && lit.color.w == plain.color.w);
    CHECK(probe.calls > 0);

    probe.visibility = 0.0;
    const render::VolumetricCloudLayerReferenceResult dark =
        render::EvaluateVolumetricCloudLayerReference(input);
    input.opaqueShadow = nullptr;
    input.lights[0].illuminance = Vec3d();
    const render::VolumetricCloudLayerReferenceResult unlit =
        render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(CloudNearRelative(dark.color.x, unlit.color.x, 1.0e-12) && dark.color.w == plain.color.w);
    CHECK(dark.color.x < plain.color.x && dark.color.x > 0.0);

    input.opaqueShadow = &CloudOpaqueProbeVisibility;
    input.lights[0].illuminance = Vec3d(1.0, 1.0, 1.0);
    input.cameraKm = Vec3d(0.0, 0.0, 20000.0);
    input.direction = Vec3d(1.0, 0.0, 0.0);
    probe.calls = 0;
    (void)render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(probe.calls == 0);
}

namespace {

// 공중 원근 콜백 시험 문맥이다: 돌려줄 (휘도, 투과율), 부른 수, 마지막으로 받은 위치다.
struct CloudAerialProbe {
    Vec4d value{0.0, 0.0, 0.0, 1.0};
    uint32 calls = 0;
    Vec3d position;
};

Vec4d CloudAerialProbeValue(const Vec3d& translatedCm, const void* context) noexcept {
    CloudAerialProbe& probe = *static_cast<CloudAerialProbe*>(const_cast<void*>(context));
    ++probe.calls;
    probe.position = translatedCm;
    return probe.value;
}

} // namespace

// 공중 원근(44.5f절 VC6a — UE :1516–1541): (1) (0, 1)을 돌려주면 콜백 없음과 byte 같고, (2) 상수
// (L_ap, T_ap)면 L = L_ap × (1 − T̄) + T_ap × L이고 투과율은 그대로이며 콜백은 tAP 점(광선 위, 층
// 안)에서 한 번 불린다, (3) 층과 만나지 않는 광선은 부르지 않는다.
TEST(Renderer_VolumetricCloudLayerReferenceAerialPerspective) {
    render::RenderVolumetricCloudDesc cloud = DefaultCloud();
    cloud.layerBottomAltitudeKm = 1.0f;
    cloud.layerHeightKm = 1.0f;
    render::VolumetricCloudLayerReferenceInput input;
    input.layer = render::VolumetricCloudLayerOf(cloud, render::RenderSkyAtmosphereDesc{});
    input.cameraKm = Vec3d();
    input.direction = Vec3d(0.6, 0.0, 0.8);
    input.depthCm = 1.0e12;
    input.sampleCountMax = 64.0;
    input.settings.sampleMinCount = 64;
    input.shadowSampleCount = 10.0;
    input.shadowTracingDistanceCm = 15.0 * CloudKm;
    input.extinction = Vec3d(0.0005, 0.0005, 0.0005);
    input.albedo = Vec3d(0.5, 0.5, 0.5);
    input.emissive = Vec3d(0.001, 0.002, 0.003);
    input.lights[0].toLight = Vec3d(0.0, 0.0, 1.0);
    input.lights[0].illuminance = Vec3d(1.0, 1.0, 1.0);
    input.lights[0].enabled = true;
    const render::VolumetricCloudLayerReferenceResult plain =
        render::EvaluateVolumetricCloudLayerReference(input);

    CloudAerialProbe probe;
    input.aerialPerspective = &CloudAerialProbeValue;
    input.aerialPerspectiveContext = &probe;
    const render::VolumetricCloudLayerReferenceResult identity =
        render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(identity.color.x == plain.color.x && identity.color.y == plain.color.y &&
          identity.color.z == plain.color.z && identity.color.w == plain.color.w);
    CHECK(probe.calls == 1);

    probe.value = Vec4d(0.2, 0.3, 0.4, 0.25);
    probe.calls = 0;
    const render::VolumetricCloudLayerReferenceResult covered =
        render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(probe.calls == 1);
    // 투과율은 넓게(멈춤 문턱 위) 남아 회색 값이 평균 그대로다.
    const double mean = plain.color.w;
    CHECK(mean > 0.1 && mean < 0.99);
    CHECK(CloudNearRelative(covered.color.x, 0.2 * (1.0 - mean) + 0.25 * plain.color.x, 1.0e-12));
    CHECK(CloudNearRelative(covered.color.y, 0.3 * (1.0 - mean) + 0.25 * plain.color.y, 1.0e-12));
    CHECK(CloudNearRelative(covered.color.z, 0.4 * (1.0 - mean) + 0.25 * plain.color.z, 1.0e-12));
    CHECK(covered.color.w == plain.color.w && covered.depthKm.x == plain.depthKm.x);
    // tAP 점은 광선 위이고 앞 깊이 출력과 같은 거리다.
    const double alongCm = Dot(probe.position, input.direction);
    CHECK(CloudNearRelative(alongCm, plain.depthKm.x * CloudKm, 1.0e-9));
    CHECK((probe.position - input.direction * alongCm).Length() < 1.0e-6);

    input.cameraKm = Vec3d(0.0, 0.0, 20000.0);
    input.direction = Vec3d(1.0, 0.0, 0.0);
    probe.calls = 0;
    (void)render::EvaluateVolumetricCloudLayerReference(input);
    CHECK(probe.calls == 0);
}

// 반투명 위 구름 칸(44.5f절 VC6h2 — UE TranslucentRendering.cpp:1238–1288): VRT view는 (1, soft,
// UV 상한)이고 UV 상한은 구름 버퍼(합성 원본 — 44.5g절 VC8e1) 크기 n의 (n − 0.51) / n이다. soft는
// 1e-4 아래로 내려가지 않는다. VRT가 아니면 적용 0, UV 상한 1이다.
TEST(Renderer_VolumetricCloudOnTranslucentConstants) {
    render::VolumetricCloudSettings settings;
    render::HeightFogConstants constants{};
    render::ApplyVolumetricCloudOnTranslucent(constants, settings, IntVec2(100, 51), true);
    CHECK(constants.cloudOnTranslucent.x == 1.0f && constants.cloudOnTranslucent.y == 0.5f);
    // 크기 100 × 51이다.
    CHECK(CloudNear(constants.cloudOnTranslucent.z, (100.0 - 0.51) / 100.0, 1.0e-6));
    CHECK(CloudNear(constants.cloudOnTranslucent.w, (51.0 - 0.51) / 51.0, 1.0e-6));
    settings.softBlendingDistanceOnTranslucentKm = 0.0f;
    render::ApplyVolumetricCloudOnTranslucent(constants, settings, IntVec2(100, 51), true);
    CHECK(constants.cloudOnTranslucent.y == 0.0001f);
    settings.softBlendingDistanceOnTranslucentKm = 2.0f;
    render::ApplyVolumetricCloudOnTranslucent(constants, settings, IntVec2(100, 51), false);
    CHECK(constants.cloudOnTranslucent.x == 0.0f && constants.cloudOnTranslucent.y == 2.0f &&
          constants.cloudOnTranslucent.z == 1.0f && constants.cloudOnTranslucent.w == 1.0f);
    // 안개 없는 상수(NoHeightFogConstants)는 끈 칸이다.
    CHECK(render::NoHeightFogConstants().cloudOnTranslucent.x == 0.0f);
}

// 네 텍셀이 같은 구름이면(가중 합 1) 텍셀 하나와 같다.
Vec4d CoverFog(const Vec4d& fog, const Vec4d& cloud, double frontKm, double traceKm,
               double distanceKm, double softKm) noexcept {
    const render::VolumetricCloudOnTranslucentTexel texel{cloud, frontKm, traceKm, 1.0};
    return render::VolumetricCloudOverTranslucentFog(
        fog, Span<const render::VolumetricCloudOnTranslucentTexel>(&texel, 1), distanceKm, softKm);
}

// 반투명 위 구름 CPU 식(44.5f절 VC6h2 — UE GetCloudLuminanceTransmittanceOverFog): 표면이 구름 앞
// 깊이보다 앞이면 안개 그대로, 뒤면 lerp((0, 0, 0, 1), 구름, 안쪽 거리 ÷ soft)를 안개 위에 덮는다.
TEST(Renderer_VolumetricCloudOverTranslucentFog) {
    const Vec4d fog(0.1, 0.2, 0.3, 0.5);
    const Vec4d cloud(0.4, 0.6, 0.8, 0.25);
    // 앞이거나 같은 깊이다.
    const Vec4d front = CoverFog(fog, cloud, 2.0, 40.0, 1.5, 0.5);
    CHECK(front.x == fog.x && front.y == fog.y && front.z == fog.z && front.w == fog.w);
    const Vec4d same = CoverFog(fog, cloud, 2.0, 40.0, 2.0, 0.5);
    CHECK(same.w == fog.w && same.x == fog.x);
    // 다 덮음(안쪽 1 km ≥ soft 0.5): rgb = 구름 + 안개 × 구름 T, T = 구름 T × 안개 T다.
    const Vec4d full = CoverFog(fog, cloud, 2.0, 40.0, 3.0, 0.5);
    CHECK(CloudNear(full.x, 0.4 + 0.1 * 0.25) && CloudNear(full.y, 0.6 + 0.2 * 0.25) &&
          CloudNear(full.z, 0.8 + 0.3 * 0.25) && CloudNear(full.w, 0.25 * 0.5));
    // 반 덮음(안쪽 0.25 km): 위 = (구름 rgb / 2, 1 − (1 − 0.25) / 2)다.
    const Vec4d half = CoverFog(fog, cloud, 2.0, 40.0, 2.25, 0.5);
    const double overT = 1.0 - 0.75 * 0.5;
    CHECK(CloudNear(half.x, 0.2 + 0.1 * overT) && CloudNear(half.z, 0.4 + 0.3 * overT) &&
          CloudNear(half.w, overT * 0.5));
    // 구름 없는 버퍼(0, 0, 0, 1)는 덮어도 그대로다(dummy).
    const Vec4d empty = CoverFog(fog, Vec4d(0.0, 0.0, 0.0, 1.0), 0.0, 40.0, 3.0, 0.5);
    CHECK(CloudNear(empty.x, fog.x) && CloudNear(empty.w, fog.w));
    // 구름 속 100 m 앞 유리다. 바로 뒤가 불투명(추적 끝 = 표면)이면 soft가 0.5 km여도 다 덮고, 추적
    // 끝이 표면보다 가까운 이웃 텍셀이어도 같다. 추적 구간의 절반이면 반만 덮는다.
    const Vec4d backed = CoverFog(fog, cloud, 0.04, 0.1, 0.1, 0.5);
    CHECK(CloudNear(backed.x, full.x) && CloudNear(backed.w, full.w));
    const Vec4d nearer = CoverFog(fog, cloud, 0.04, 0.07, 0.1, 0.5);
    CHECK(CloudNear(nearer.x, full.x) && CloudNear(nearer.w, full.w));
    const Vec4d middle = CoverFog(fog, cloud, 0.04, 0.16, 0.1, 0.5);
    CHECK(CloudNear(middle.x, half.x) && CloudNear(middle.w, half.w));
    // 물체 윤곽이다: 한 텍셀은 바로 뒤 불투명(옅은 구름), 다른 텍셀은 하늘(짙은 구름, 추적 끝이
    // 멀다). 텍셀마다 자기 깊이로 덮어 섞으므로 하늘 텍셀의 짙은 구름은 soft 거리만큼만 든다.
    const Vec4d thin(0.05, 0.05, 0.05, 0.8);
    const Vec4d thick(0.9, 0.9, 0.9, 0.05);
    const render::VolumetricCloudOnTranslucentTexel edge[] = {{thin, 0.06, 0.12, 0.5},
                                                              {thick, 0.06, 65504.0, 0.5}};
    const Vec4d none(0.0, 0.0, 0.0, 1.0);
    const Vec4d mixed = render::VolumetricCloudOverTranslucentFog(
        none, Span<const render::VolumetricCloudOnTranslucentTexel>(edge, 2), 0.12, 0.6);
    CHECK(CloudNear(mixed.w, 0.5 * 0.8 + 0.5 * (1.0 - 0.95 * 0.1)));
    CHECK(CloudNear(mixed.x, 0.5 * 0.05 + 0.5 * 0.9 * 0.1));
}

// 호스트가 프레임마다 준 구름 설정이 다음 ApplyFrame의 view 결과에 실린다(44.5f절 VC6h2 설정 전달).
// 주지 않으면 RendererDesc 값이다.
TEST(Renderer_VolumetricCloudSettingsReachViews) {
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    render::Renderer renderer(allocator, {&scheduler, render::DefaultFrameSlots});
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = IntVec2(32, 32);
    view.bufferSize = IntVec2(32, 32);
    render::RendererFramePacket packet;
    packet.scene = render::RenderSceneId{4, 1, 0};
    packet.views = Span<const render::ViewDesc>(&view, 1);
    REQUIRE(renderer.ApplyFrame(packet, 1));
    REQUIRE(renderer.Views().Size() == 1);
    CHECK(renderer.Views()[0].volumetricCloudSettings.softBlendingDistanceOnTranslucentKm == 0.5f);

    render::VolumetricCloudSettings settings;
    settings.softBlendingDistanceOnTranslucentKm = 0.06f;
    settings.renderTargetMode = 3;
    renderer.SetVolumetricCloudSettings(settings);
    REQUIRE(renderer.ApplyFrame(packet, 2));
    REQUIRE(renderer.Views().Size() == 1);
    CHECK(renderer.Views()[0].volumetricCloudSettings.softBlendingDistanceOnTranslucentKm == 0.06f);
    CHECK(renderer.Views()[0].volumetricCloudSettings.renderTargetMode == 3);
}

// 늦은 안개의 반투명 위 구름 조건(44.5f절 VC6h3 — UE
// ShouldVolumetricCloudsApplyFogDuringUpsamplingForCloudOnTranslucent): CVar와 늦은 안개 표지(Mode
// 0 ∧ 늦게 ∧ view 안개 — ApplyVolumetricCloudFog)가 모두 켜져야 한다.
TEST(Renderer_VolumetricCloudFogsCloudOnTranslucent) {
    render::VolumetricCloudSettings settings;
    render::VolumetricCloudConstants constants{};
    // 늦은 안개 표지: 늦게 ∧ Mode 0 ∧ 안개.
    render::ApplyVolumetricCloudFog(constants, settings, true, true, false, 0u);
    CHECK(constants.cloudFog.z == 1.0f);
    CHECK(!render::VolumetricCloudFogsCloudOnTranslucent(settings, constants));
    settings.applyFogLateCloudOnTranslucent = true;
    CHECK(render::VolumetricCloudFogsCloudOnTranslucent(settings, constants));
    // Mode 1은 늦은 안개가 없다(추적 안 안개).
    render::ApplyVolumetricCloudFog(constants, settings, true, true, false, 1u);
    CHECK(!render::VolumetricCloudFogsCloudOnTranslucent(settings, constants));
    // view 안개가 없다.
    render::ApplyVolumetricCloudFog(constants, settings, false, false, false, 0u);
    CHECK(!render::VolumetricCloudFogsCloudOnTranslucent(settings, constants));
    // 늦은 안개를 끄면 추적 안이다.
    settings.applyFogLate = false;
    render::ApplyVolumetricCloudFog(constants, settings, true, true, false, 0u);
    CHECK(!render::VolumetricCloudFogsCloudOnTranslucent(settings, constants));
}

// 추적 CS 선택(44.5g절 VC8a — UE ShouldUseComputeForCloudTracing): 모든 조건이 맞을 때만 CS이고
// 하나라도 빠지면 PS다. CVar 기본값은 CS를 막지 않는다.
TEST(VolumetricCloud_TraceUsesCompute) {
    CHECK(!render::VolumetricCloudSettings{}.disableCompute);
    const render::VolumetricCloudComputeSupport all{false, true, true, true, false, true, true};
    CHECK(render::VolumetricCloudTraceUsesCompute(all));
    render::VolumetricCloudComputeSupport support = all;
    support.disableCompute = true;
    CHECK(!render::VolumetricCloudTraceUsesCompute(support));
    support = all;
    support.colorStorage = false;
    CHECK(!render::VolumetricCloudTraceUsesCompute(support));
    support = all;
    support.depthStorage = false;
    CHECK(!render::VolumetricCloudTraceUsesCompute(support));
    support = all;
    support.computeShader = false;
    CHECK(!render::VolumetricCloudTraceUsesCompute(support));
    support = all;
    support.multisample = true;
    CHECK(!render::VolumetricCloudTraceUsesCompute(support));
    support = all;
    support.targetStorage = false;
    CHECK(!render::VolumetricCloudTraceUsesCompute(support));
    // R16Float storage 쓰기가 없으면 holdout 쓰기 slot 2를 묶지 못해 PS다(44.5g절 VC8e2).
    support = all;
    support.holdoutStorage = false;
    CHECK(!render::VolumetricCloudTraceUsesCompute(support));

    // 직접 배치 장면 색 Storage 용도(44.5g절 VC8b): 바로 섞음 ∧ 1표본 ∧ CS 켬 ∧ 형식 능력이다.
    CHECK(render::VolumetricCloudSceneColorStorage(true, 1, false, true));
    CHECK(!render::VolumetricCloudSceneColorStorage(false, 1, false, true));
    CHECK(!render::VolumetricCloudSceneColorStorage(true, 4, false, true));
    CHECK(!render::VolumetricCloudSceneColorStorage(true, 1, true, true));
    CHECK(!render::VolumetricCloudSceneColorStorage(true, 1, false, false));

    // 추적 출력 칸(44.5g절 VC8b)은 바로 섞을 때만 1이다(기본 0 — 추적 텍스처 갈래).
    render::VolumetricCloudConstants constants{};
    CHECK(constants.cloudTraceOutput.x == 0.0f);
    render::ApplyVolumetricCloudTraceOutput(constants, true, false, false);
    CHECK(constants.cloudTraceOutput.x == 1.0f && constants.cloudTraceOutput.y == 0.0f);
    render::ApplyVolumetricCloudTraceOutput(constants, false, true, false);
    CHECK(constants.cloudTraceOutput.x == 0.0f && constants.cloudTraceOutput.y == 1.0f);
    CHECK(constants.cloudTraceOutput.z == 0.0f && constants.cloudTraceOutput.w == 0.0f);
    // holdout 덮개 누적(44.5g절 VC8e2)은 z다.
    render::ApplyVolumetricCloudTraceOutput(constants, false, false, true);
    CHECK(constants.cloudTraceOutput.x == 0.0f && constants.cloudTraceOutput.y == 0.0f &&
          constants.cloudTraceOutput.z == 1.0f && constants.cloudTraceOutput.w == 0.0f);
    // w(local 광원 그림자 표본 수 — 44.5h절 VC7b)는 Apply가 둔다.
    constants.cloudTraceOutput.w = 12.0f;
    render::ApplyVolumetricCloudTraceOutput(constants, true, true, false);
    CHECK(constants.cloudTraceOutput.x == 1.0f && constants.cloudTraceOutput.y == 1.0f &&
          constants.cloudTraceOutput.z == 0.0f && constants.cloudTraceOutput.w == 12.0f);
    // local 광원 그림자 표본 수는 0–128로 자르고, 퍼뮤테이션은 요청 ∧ CS면 1이다.
    render::VolumetricCloudSettings localLights;
    CHECK(render::VolumetricCloudLocalLightsShadowSampleCount(localLights) == 12.0f);
    localLights.localLightsShadowSampleCount = 200.0f;
    CHECK(render::VolumetricCloudLocalLightsShadowSampleCount(localLights) == 128.0f);
    localLights.localLightsShadowSampleCount = -1.0f;
    CHECK(render::VolumetricCloudLocalLightsShadowSampleCount(localLights) == 0.0f);
    CHECK(render::VolumetricCloudTraceLocalLightsPermutationId(true, true) == 1u);
    CHECK(render::VolumetricCloudTraceLocalLightsPermutationId(true, false) == 0u);
    CHECK(render::VolumetricCloudTraceLocalLightsPermutationId(false, true) == 0u);

    // 빈 공간 건너뛰기(44.5h절 VC7a): 요청 ∧ CS ∧ 머티리얼 CS 있음이다. slice 깊이는 max(1, 부피
    // 깊이) km ÷ 64다.
    CHECK(render::VolumetricCloudUsesEmptySpaceSkipping(true, true, true));
    CHECK(!render::VolumetricCloudUsesEmptySpaceSkipping(false, true, true));
    CHECK(!render::VolumetricCloudUsesEmptySpaceSkipping(true, false, true));
    CHECK(!render::VolumetricCloudUsesEmptySpaceSkipping(true, true, false));
    render::VolumetricCloudSettings skipping;
    CHECK(render::VolumetricCloudEmptySpaceSkippingSliceDepthCm(skipping) == 62500.0);
    skipping.emptySpaceSkippingVolumeDepthKm = 0.5f;
    CHECK(render::VolumetricCloudEmptySpaceSkippingSliceDepthCm(skipping) == 100000.0 / 64.0);
    CHECK(render::VolumetricCloudEmptySpaceSkippingSliceCount == 64u &&
          render::VolumetricCloudEmptySpaceSkippingResolution == 32u);

    // 추적 안 지역 안개 볼륨(44.5g절 VC8d): 볼륨 있음 ∧ 늦은 안개 아님 ∧ capture 아님이다.
    CHECK(render::VolumetricCloudTraceAppliesLocalFogVolumes(true, false, 0, false));
    CHECK(render::VolumetricCloudTraceAppliesLocalFogVolumes(true, false, 1, false));
    CHECK(!render::VolumetricCloudTraceAppliesLocalFogVolumes(true, true, 0, false));
    // 늦은 안개는 Mode 0·2만이라(44.5g절 VC8e1) Mode 1·3은 늦은 안개 설정이어도 덮는다.
    const uint32 lateIgnoredModes[] = {1, 3};
    for (const uint32 mode : lateIgnoredModes) {
        CHECK(render::VolumetricCloudTraceAppliesLocalFogVolumes(true, true, mode, false));
    }

    CHECK(!render::VolumetricCloudTraceAppliesLocalFogVolumes(true, true, 2, false));

    CHECK(!render::VolumetricCloudTraceAppliesLocalFogVolumes(false, false, 1, false));
    CHECK(!render::VolumetricCloudTraceAppliesLocalFogVolumes(true, false, 1, true));

    // min/max 깊이 갈래(44.5g절 VC8c): Mode 0 ∧ 직접 배치 아님 ∧ CS ∧ min/max 항목이다.
    CHECK(render::VolumetricCloudTraceUsesMinMaxDepth(0, false, true, true));
    const uint32 otherModes[] = {1, 2, 3};
    for (const uint32 mode : otherModes) {
        CHECK(!render::VolumetricCloudTraceUsesMinMaxDepth(mode, false, true, true));
    }

    CHECK(!render::VolumetricCloudTraceUsesMinMaxDepth(0, true, true, true));
    CHECK(!render::VolumetricCloudTraceUsesMinMaxDepth(0, false, false, true));
    CHECK(!render::VolumetricCloudTraceUsesMinMaxDepth(0, false, true, false));
}

// VC6d3·VC6h1·VC8a·VC7a·VC7b CVar가 등록되어 설정 값이 들어간다(등록이 빠지면 기본값에 머문다).
TEST(Renderer_VolumetricCloudLaterCVarsAreRegistered) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const assignments[][2] = {
        {"render.sky_light.real_time_capture.shadow_from_opaque", "1"},
        {"render.volumetric_cloud.high_quality_aerial_perspective", "1"},
        {"render.volumetric_cloud.disable_compute", "1"},
        {"render.volumetric_cloud.empty_space_skipping", "1"},
        {"render.volumetric_cloud.empty_space_skipping.volume_depth", "20"},
        {"render.volumetric_cloud.empty_space_skipping.start_tracing_slice_bias", "2"},
        {"render.volumetric_cloud.empty_space_skipping.sample_corners", "0"},
        {"render.volumetric_cloud.enable_local_lights_sampling", "1"},
        {"render.volumetric_cloud.local_lights.shadow_sample_count", "24"}};
    for (const auto& assignment : assignments) {
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                      assignment[1]));
    }

    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const render::VolumetricCloudSettings cloud = render::VolumetricCloudSettingsFromCVars();
    CHECK(cloud.skyCaptureShadowFromOpaque && cloud.highQualityAerialPerspective &&
          cloud.disableCompute);
    CHECK(cloud.emptySpaceSkipping && cloud.emptySpaceSkippingVolumeDepthKm == 20.0f &&
          cloud.emptySpaceSkippingStartTracingSliceBias == 2.0f &&
          !cloud.emptySpaceSkippingSampleCorners);
    CHECK(cloud.localLightsSampling && cloud.localLightsShadowSampleCount == 24.0f);
}

} // namespace rocks::test
