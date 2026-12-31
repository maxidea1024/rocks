#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RenderLightTable.h>
#include <Renderer/VolumetricCloud.h>
#include <Renderer/VolumetricCloudShadow.h>
#include <TestSupport/Test.h>

// VC4a CPU 시험이다(Docs/Design/Renderer 44.5d절): 맵 조건·해상도, 행렬(행렬 코드와 독립인 손 계산
// 값 — 축·부호·uv 방향·4R·z 식), pixel 격자 snap, 표본 수, 1/2 추적 오프셋, texel 참조(UE MainPS
// 갈래 넷), 2×2 축소, 추적 복제, 표본 함수.
namespace rocks::test {
namespace volumetric_cloud_shadow_tests_file {

constexpr double ShadowTestKm = 100000.0;

bool ShadowNear(double value, double expected, double tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance;
}

// 대기 태양 0번이 구름 그림자를 드리우는 광원이다(direction은 광원 쪽).
render::RenderLightDesc ShadowSun(const Vec3d& toLight) noexcept {
    render::RenderLightDesc light;
    light.kind = render::RenderLightKind::Directional;
    light.direction = toLight;
    light.atmosphereSunLightIndex = 0;
    light.castCloudShadows = true;
    return light;
}

// 행성 중심 (0, 0, −r) km, 바닥·꼭대기 고도 km의 층이다(world 원점이 지면).
render::VolumetricCloudLayer ShadowLayer(double planetKm, double bottomKm, double topKm) noexcept {
    render::VolumetricCloudLayer layer;
    layer.centerKm = Vec3d(0.0, 0.0, -planetKm);
    layer.planetRadiusKm = planetKm;
    layer.bottomRadiusKm = planetKm + bottomKm;
    layer.topRadiusKm = planetKm + topKm;
    return layer;
}

render::VolumetricCloudSettings ShadowSettingsNoSnap() noexcept {
    render::VolumetricCloudSettings settings;
    settings.shadowMapSnapToPixelGrid = false;
    return settings;
}

Vec3d ShadowClip(const Mat4d& matrix, const Vec3d& position) noexcept {
    const Vec4d clip = Vec4d::Point(position) * matrix;
    return Vec3d(clip.x / clip.w, clip.y / clip.w, clip.z / clip.w);
}

double ShadowConstantExtinction(const Vec3d&, const void* context) noexcept {
    return *static_cast<const double*>(context);
}

// 구름 sky AO 시험 값이다(44.5e절 VC5): 지구 크기 행성, 층 5–15 km, 기본 snap 20 km면 R = 15 + 20
// = 35 km, far 70 km다.
constexpr double SkyAoPlanetKm = 6360.0;
constexpr double SkyAoBottomKm = 5.0;
constexpr double SkyAoTopKm = 15.0;
constexpr double SkyAoDepthRangeKm = 35.0;

render::RenderSkyLightDesc SkyAoLight() noexcept {
    render::RenderSkyLightDesc sky;
    sky.present = true;
    sky.cloudAmbientOcclusion = true;
    return sky;
}

// 층 안(행성 중심 거리로 본 고도가 [바닥, 꼭대기])만 sigma인 매질이다.
struct SkyAoMedium {
    render::VolumetricCloudLayer layer;
    double sigma = 0.0;
};

double SkyAoLayerExtinction(const Vec3d& worldCm, const void* context) noexcept {
    const SkyAoMedium& medium = *static_cast<const SkyAoMedium*>(context);
    const double radiusKm = (worldCm / ShadowTestKm - medium.layer.centerKm).Length();
    return radiusKm >= medium.layer.bottomRadiusKm && radiusKm <= medium.layer.topRadiusKm
               ? medium.sigma
               : 0.0;
}

render::VolumetricCloudShadowTexel SkyAoTexel(double depth, double extinction,
                                              double opticalDepth) noexcept {
    render::VolumetricCloudShadowTexel texel;
    texel.frontDepthKm = depth;
    texel.meanExtinction = extinction;
    texel.maxOpticalDepth = opticalDepth;
    return texel;
}

} // namespace volumetric_cloud_shadow_tests_file

using namespace volumetric_cloud_shadow_tests_file;

// 맵 조건(UE ShouldRenderCloudShadowmap)과 해상도(512 × 배율 버림, 최대 자름)다.
TEST(Renderer_VolumetricCloudShadowMapWantedAndResolution) {
    render::VolumetricCloudSettings settings;
    render::RenderLightDesc light = ShadowSun(Vec3d(0.0, 0.0, 1.0));
    CHECK(render::VolumetricCloudShadowMapWanted(&light, settings));
    CHECK(!render::VolumetricCloudShadowMapWanted(nullptr, settings));
    light.cloudShadowStrength = 0.0f;
    CHECK(!render::VolumetricCloudShadowMapWanted(&light, settings));
    light.cloudShadowStrength = 1.0f;
    light.castCloudShadows = false;
    CHECK(!render::VolumetricCloudShadowMapWanted(&light, settings));
    light.castCloudShadows = true;
    light.atmosphereSunLightIndex = render::RenderNoAtmosphereSunLight;
    CHECK(!render::VolumetricCloudShadowMapWanted(&light, settings));
    light.atmosphereSunLightIndex = 1;
    CHECK(render::VolumetricCloudShadowMapWanted(&light, settings));
    settings.shadowMap = false;
    CHECK(!render::VolumetricCloudShadowMapWanted(&light, settings));

    settings.shadowMap = true;
    CHECK(render::VolumetricCloudShadowMapResolution(light, settings) == 512);
    light.cloudShadowMapResolutionScale = 1.3f;
    CHECK(render::VolumetricCloudShadowMapResolution(light, settings) == 665);
    light.cloudShadowMapResolutionScale = 8.0f;
    CHECK(render::VolumetricCloudShadowMapResolution(light, settings) == 2048);
    settings.shadowMapMaxResolution = 300;
    CHECK(render::VolumetricCloudShadowMapResolution(light, settings) == 300);
}

// 천정 태양(광원 쪽 +Z, d = −Z)의 손 계산 값이다: up은 (1,0,0) 갈래, view X = up × Z = +Y world,
// Y = Z × X = +X world. 기준점은 clip (0, 0)·z 0.5(광원 거리 L = 2R, far = 2L), 광원 위치는 z 1,
// world +Y R은 clip x 0.5(u 증가), +X R은 clip y 0.5(v 감소), 2R은 맵 끝(한 변 4R)이다.
TEST(Renderer_VolumetricCloudShadowMapZenithAxes) {
    const render::VolumetricCloudLayer layer = ShadowLayer(6360.0, 5.0, 15.0);
    const render::VolumetricCloudSettings settings = ShadowSettingsNoSnap();
    const render::RenderLightDesc light = ShadowSun(Vec3d(0.0, 0.0, 1.0));
    const Vec3d camera(0.0, 0.0, 100.0);
    const render::VolumetricCloudShadowMap map =
        render::VolumetricCloudShadowMapOf(layer, light, settings, camera, 0);
    const double radius = 150.0 * ShadowTestKm;
    CHECK(map.traceDirection == Vec3d(0.0, 0.0, -1.0));
    CHECK(ShadowNear(map.farDepthKm, 600.0, 1e-9));
    // 카메라 아래 표면 (0, 0, 0)은 snap 격자(20 km)에 놓인다.
    CHECK(ShadowNear(map.anchorCm.Length(), 0.0, 1e-6));
    CHECK(map.lightPositionCm.z > map.anchorCm.z);
    CHECK(ShadowNear(map.lightPositionCm.z, 2.0 * radius, 1e-6));

    const Vec3d anchor = ShadowClip(map.worldToLightClip, map.anchorCm);
    CHECK(ShadowNear(anchor.x, 0.0, 1e-9) && ShadowNear(anchor.y, 0.0, 1e-9));
    CHECK(ShadowNear(anchor.z, 0.5, 1e-9));
    CHECK(ShadowNear(ShadowClip(map.worldToLightClip, map.lightPositionCm).z, 1.0, 1e-9));
    const Vec3d plusY = ShadowClip(map.worldToLightClip, Vec3d(0.0, radius, 0.0));
    CHECK(ShadowNear(plusY.x, 0.5, 1e-9) && ShadowNear(plusY.y, 0.0, 1e-9));
    const Vec3d plusX = ShadowClip(map.worldToLightClip, Vec3d(radius, 0.0, 0.0));
    CHECK(ShadowNear(plusX.x, 0.0, 1e-9) && ShadowNear(plusX.y, 0.5, 1e-9));
    CHECK(ShadowNear(ShadowClip(map.worldToLightClip, Vec3d(0.0, 2.0 * radius, 0.0)).x, 1.0, 1e-9));

    // 역행렬과 translated 행렬은 같은 점을 같은 clip으로 보낸다.
    const Vec3d point(1234.0, -5678.0, 900.0);
    const Mat4d translated = render::VolumetricCloudShadowTranslatedToClip(map, camera);
    const Vec3d viaTranslated = ShadowClip(translated, point - camera);
    const Vec3d viaWorld = ShadowClip(map.worldToLightClip, point);
    CHECK(ShadowNear(viaTranslated.x, viaWorld.x, 1e-12) &&
          ShadowNear(viaTranslated.z, viaWorld.z, 1e-12));
    const Mat4d back = render::VolumetricCloudShadowClipToTranslated(map, camera);
    const Vec4d restored = Vec4d(viaWorld.x, viaWorld.y, viaWorld.z, 1.0) * back;
    CHECK(ShadowNear(restored.x / restored.w, point.x - camera.x, 1e-3));
    CHECK(ShadowNear(restored.z / restored.w, point.z - camera.z, 1e-3));
}

// 기운 태양(장면 CL 방향 — up (0,0,1) 갈래)은 광선을 따라 clip xy가 그대로이고 z만 줄며, 기준점이
// 맵 가운데·z 0.5다. 광원 거리 덮어쓰기는 far와 z를 바꾼다.
TEST(Renderer_VolumetricCloudShadowMapTiltedAndOverride) {
    const render::VolumetricCloudLayer layer = ShadowLayer(6360.0, 5.0, 15.0);
    render::VolumetricCloudSettings settings = ShadowSettingsNoSnap();
    const Vec3d toLight = Vec3d(0.6, -0.3, 0.74).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    const render::RenderLightDesc light = ShadowSun(toLight);
    const render::VolumetricCloudShadowMap map =
        render::VolumetricCloudShadowMapOf(layer, light, settings, Vec3d(0.0, 0.0, 100.0), 0);
    CHECK(ShadowNear(Dot(map.traceDirection, toLight), -1.0, 1e-12));
    const Vec3d anchor = ShadowClip(map.worldToLightClip, map.anchorCm);
    CHECK(ShadowNear(anchor.x, 0.0, 1e-9) && ShadowNear(anchor.y, 0.0, 1e-9) &&
          ShadowNear(anchor.z, 0.5, 1e-9));
    const Vec3d along = ShadowClip(map.worldToLightClip, map.anchorCm + map.traceDirection * 1.0e6);
    CHECK(ShadowNear(along.x, 0.0, 1e-9) && ShadowNear(along.y, 0.0, 1e-9));
    CHECK(ShadowNear(along.z, 0.5 - 1.0e6 / (600.0 * ShadowTestKm), 1e-9));
    // up (0,0,1) 갈래: view X = up × d는 수평이고 world +Z 쪽 점은 clip y가 커진다(v 감소).
    const Vec3d raised = ShadowClip(map.worldToLightClip, map.anchorCm + Vec3d(0.0, 0.0, 1.0e6));
    CHECK(raised.y > 0.0);

    settings.shadowMapLightDistanceOverride = 50.0f;
    const render::VolumetricCloudShadowMap overridden =
        render::VolumetricCloudShadowMapOf(layer, light, settings, Vec3d(0.0, 0.0, 100.0), 0);
    CHECK(ShadowNear(overridden.farDepthKm, 100.0, 1e-9));
    CHECK(ShadowNear((overridden.anchorCm - overridden.lightPositionCm).Length(),
                     50.0 * ShadowTestKm, 1e-3));
}

// 기준점 snap(20 km 격자 — UE (x + s/2) 내림)과 pixel 격자 snap(world 원점 clip × 해상도/4가
// 정수)이다.
TEST(Renderer_VolumetricCloudShadowMapSnapping) {
    const render::VolumetricCloudLayer layer = ShadowLayer(6360.0, 5.0, 15.0);
    render::VolumetricCloudSettings settings;
    const render::RenderLightDesc light =
        ShadowSun(Vec3d(0.2, 0.3, 0.9).NormalizedOr(Vec3d(0.0, 0.0, 1.0)));
    const Vec3d camera(1234567.0, -987654.0, 50000.0);
    const render::VolumetricCloudShadowMap map =
        render::VolumetricCloudShadowMapOf(layer, light, settings, camera, 0);
    const double snap = 20.0 * ShadowTestKm;
    const double components[] = {map.anchorCm.x, map.anchorCm.y, map.anchorCm.z};
    for (const double value : components) {
        const double cells = value / snap;
        CHECK(ShadowNear(cells, platform::PlatformMath::Floor(cells + 0.5), 1e-9));
    }

    const Vec3d origin = ShadowClip(map.worldToLightClip, Vec3d());
    const double grid = 512.0 * 0.25;
    CHECK(ShadowNear(origin.x * grid, platform::PlatformMath::Floor(origin.x * grid + 0.5), 1e-6));
    CHECK(ShadowNear(origin.y * grid, platform::PlatformMath::Floor(origin.y * grid + 0.5), 1e-6));
}

// 표본 수 = b + max(0, 지평 배수 − 1)·b·clamp(0.2 ÷ |cos|, 0, 1), b = max(4, min(16 × 배율,
// 최대))와 1/2 추적 오프셋 순환(frame mod 4: (0,0)·(1,1)·(1,0)·(0,1))이다.
TEST(Renderer_VolumetricCloudShadowMapSamplesAndTracing) {
    const render::VolumetricCloudLayer layer = ShadowLayer(6360.0, 5.0, 15.0);
    render::VolumetricCloudSettings settings;
    render::RenderLightDesc light = ShadowSun(Vec3d(0.0, 0.0, 1.0));
    const Vec3d camera(0.0, 0.0, 100.0);
    CHECK(ShadowNear(
        render::VolumetricCloudShadowMapOf(layer, light, settings, camera, 0).sampleCount, 19.2,
        1e-6));
    light.direction = Vec3d(0.995, 0.0, 0.1).NormalizedOr(Vec3d(0.0, 0.0, 1.0));
    CHECK(ShadowNear(
        render::VolumetricCloudShadowMapOf(layer, light, settings, camera, 0).sampleCount, 32.0,
        1e-6));
    settings.shadowMapRaySampleHorizonMultiplier = 0.5f;
    CHECK(ShadowNear(
        render::VolumetricCloudShadowMapOf(layer, light, settings, camera, 0).sampleCount, 16.0,
        1e-6));
    settings.shadowMapRaySampleHorizonMultiplier = 2.0f;
    light.cloudShadowRaySampleCountScale = 0.25f;
    light.direction = Vec3d(0.0, 0.0, 1.0);
    CHECK(ShadowNear(
        render::VolumetricCloudShadowMapOf(layer, light, settings, camera, 0).sampleCount, 4.8,
        1e-6));
    settings.shadowMapRaySampleMaxCount = 2.0f;
    light.cloudShadowRaySampleCountScale = 1.0f;
    CHECK(ShadowNear(
        render::VolumetricCloudShadowMapOf(layer, light, settings, camera, 0).sampleCount, 4.8,
        1e-6));

    settings = render::VolumetricCloudSettings{};
    const render::VolumetricCloudShadowMap full =
        render::VolumetricCloudShadowMapOf(layer, light, settings, camera, 3);
    CHECK(full.tracingResolution == 512 && full.tracingScale == 1 &&
          full.tracingOffset == IntVec2());
    settings.shadowMapTemporalNewFrameWeight = 0.5f;
    const IntVec2 offsets[] = {IntVec2(0, 0), IntVec2(1, 1), IntVec2(1, 0), IntVec2(0, 1)};
    for (uint64 frame = 0; frame < 8; ++frame) {
        const render::VolumetricCloudShadowMap half =
            render::VolumetricCloudShadowMapOf(layer, light, settings, camera, frame);
        CHECK(half.tracingResolution == 256 && half.tracingScale == 2);
        CHECK(half.tracingOffset == offsets[frame % 4]);
    }
}

// texel 참조(UE MainPS 갈래): 층 위에서 내려오는 광선은 앞 깊이 = TMin + 첫 표본, 평균 소멸 = 세기
// × σ, 최대 광학 깊이 = 세기 × σ × 표본 수 × Δ다. 꼭대기를 못 만나면 (far, 0, 0), 바닥 아래
// 안쪽에서 시작하면 (0, 0, 0)이고, bias는 더한 뒤 0 아래를 자른다.
TEST(Renderer_VolumetricCloudShadowTexelReference) {
    const render::VolumetricCloudLayer layer = ShadowLayer(6360.0, 5.0, 15.0);
    const render::VolumetricCloudSettings settings = ShadowSettingsNoSnap();
    render::RenderLightDesc light = ShadowSun(Vec3d(0.0, 0.0, 1.0));
    light.cloudShadowStrength = 0.5f;
    const Vec3d camera(0.0, 0.0, 100.0);
    const render::VolumetricCloudShadowMap map =
        render::VolumetricCloudShadowMapOf(layer, light, settings, camera, 0);
    const double sigma = 0.02;
    // 맵 가운데 texel(256, 256)은 기준점에서 반 texel(600 km ÷ 512 ÷ 2) 옆이라 곡률 차가 1 m
    // 안이다.
    const render::VolumetricCloudShadowTexel center = render::EvaluateVolumetricCloudShadowTexel(
        layer, map, IntVec2(256, 256), ShadowConstantExtinction, &sigma);
    const double count = 19.0;
    const double lengthKm = 10.0;
    CHECK(ShadowNear(center.meanExtinction, 0.5 * sigma, 1e-12));
    CHECK(ShadowNear(center.maxOpticalDepth, 0.5 * sigma * count * lengthKm * 1000.0 / 19.2, 1e-3));
    CHECK(ShadowNear(center.frontDepthKm, 300.0 - 15.0 + 0.5 * lengthKm / 19.2, 2e-3));
    const render::VolumetricCloudShadowTexel empty =
        render::EvaluateVolumetricCloudShadowTexel(layer, map, IntVec2(256, 256), nullptr, nullptr);
    CHECK(empty.meanExtinction == 0.0 && empty.maxOpticalDepth == 0.0);
    CHECK(ShadowNear(empty.frontDepthKm, 300.0 - 5.0, 2e-3));

    light.cloudShadowDepthBias = -400.0f;
    const render::VolumetricCloudShadowMap biased =
        render::VolumetricCloudShadowMapOf(layer, light, settings, camera, 0);
    CHECK(render::EvaluateVolumetricCloudShadowTexel(layer, biased, IntVec2(256, 256),
                                                     ShadowConstantExtinction, &sigma)
              .frontDepthKm == 0.0);

    // 작은 행성(반지름 100 km)은 맵 귀퉁이(기준점에서 300 km 옆)가 층 꼭대기를 못 만난다.
    const render::VolumetricCloudLayer small = ShadowLayer(100.0, 1.0, 2.0);
    light.cloudShadowDepthBias = 0.0f;
    const render::VolumetricCloudShadowMap smallMap =
        render::VolumetricCloudShadowMapOf(small, light, settings, camera, 0);
    const render::VolumetricCloudShadowTexel corner = render::EvaluateVolumetricCloudShadowTexel(
        small, smallMap, IntVec2(0, 0), ShadowConstantExtinction, &sigma);
    CHECK(corner.frontDepthKm == smallMap.farDepthKm && corner.maxOpticalDepth == 0.0);

    // 광원 거리 0.5 km면 near 평면이 층 바닥 아래(행성 안쪽)라 (0, 0, 0)이다.
    render::VolumetricCloudSettings near = settings;
    near.shadowMapLightDistanceOverride = 0.5f;
    const render::VolumetricCloudShadowMap inside =
        render::VolumetricCloudShadowMapOf(small, light, near, camera, 0);
    const render::VolumetricCloudShadowTexel under = render::EvaluateVolumetricCloudShadowTexel(
        small, inside, IntVec2(256, 256), ShadowConstantExtinction, &sigma);
    CHECK(under.frontDepthKm == 0.0 && under.meanExtinction == 0.0 && under.maxOpticalDepth == 0.0);
}

// 2×2 축소(UE 깊이 식 = 음수 아닌 깊이의 평균), 출력 크기 내림, 추적 복제 원천이다.
TEST(Renderer_VolumetricCloudShadowFilterAndTracingSource) {
    render::VolumetricCloudShadowTexel quad[4];
    const double depths[] = {1.0, 2.0, 3.0, 6.0};
    for (uint32 index = 0; index < 4; ++index) {
        quad[index].frontDepthKm = depths[index];
        quad[index].meanExtinction = 0.01 * (index + 1);
        quad[index].maxOpticalDepth = 1.0 * index;
    }

    const render::VolumetricCloudShadowTexel filtered =
        render::FilterVolumetricCloudShadowQuad(quad);
    CHECK(ShadowNear(filtered.frontDepthKm, 3.0, 1e-12));
    CHECK(ShadowNear(filtered.meanExtinction, 0.025, 1e-12));
    CHECK(ShadowNear(filtered.maxOpticalDepth, 1.5, 1e-12));
    CHECK(render::VolumetricCloudShadowFilteredSize(IntVec2(665, 512)) == IntVec2(332, 256));
    CHECK(render::VolumetricCloudShadowTracingSource(IntVec2(5, 7), 2) == IntVec2(2, 3));
    CHECK(render::VolumetricCloudShadowTracingSource(IntVec2(5, 7), 1) == IntVec2(5, 7));
}

// 표본 함수(UE GetCloudVolumetricShadow): 깊이 = saturate(1 − z) × far, OD = min(최대, 평균 소멸 ×
// (깊이 − 앞) × 1000), 앞보다 가까우면 0이다. bilinear는 texel 중심 사이를 선형으로 잇는다.
TEST(Renderer_VolumetricCloudShadowSample) {
    const render::VolumetricCloudLayer layer = ShadowLayer(6360.0, 5.0, 15.0);
    const render::VolumetricCloudSettings settings = ShadowSettingsNoSnap();
    const render::RenderLightDesc light = ShadowSun(Vec3d(0.0, 0.0, 1.0));
    const render::VolumetricCloudShadowMap map =
        render::VolumetricCloudShadowMapOf(layer, light, settings, Vec3d(0.0, 0.0, 100.0), 0);
    render::VolumetricCloudShadowTexel texels[4];
    for (render::VolumetricCloudShadowTexel& texel : texels) {
        texel.frontDepthKm = 290.0;
        texel.meanExtinction = 0.001;
        texel.maxOpticalDepth = 3.0;
    }

    const Span<const render::VolumetricCloudShadowTexel> view(texels);
    double depth = -1.0;
    // 기준점은 광원에서 300 km(z 0.5)라 OD = min(3, 0.001 × 10 km × 1000) = 3이다.
    const double ground = render::SampleVolumetricCloudShadow(
        view, IntVec2(2, 2), map.worldToLightClip, map.farDepthKm, map.anchorCm, &depth);
    CHECK(ShadowNear(depth, 3.0, 1e-9) &&
          ShadowNear(ground, platform::PlatformMath::Exp(-3.0), 1e-9));
    // 앞 깊이보다 광원에 가까우면(z 1 − 289 ÷ 600) 그림자가 없다.
    const Vec3d above = map.anchorCm + Vec3d(0.0, 0.0, 11.0 * ShadowTestKm);
    CHECK(render::SampleVolumetricCloudShadow(view, IntVec2(2, 2), map.worldToLightClip,
                                              map.farDepthKm, above, &depth) == 1.0);
    CHECK(depth == 0.0);
    // 앞 깊이에서 5 km 안이면 OD = 0.001 × 5000 = 5 → 최대 3으로 잘린다 / 1 km면 1이다.
    const Vec3d inside = map.anchorCm + Vec3d(0.0, 0.0, 9.0 * ShadowTestKm);
    (void)render::SampleVolumetricCloudShadow(view, IntVec2(2, 2), map.worldToLightClip,
                                              map.farDepthKm, inside, &depth);
    CHECK(ShadowNear(depth, 1.0, 1e-6));

    // bilinear: 왼쪽 열 최대 광학 깊이 0, 오른쪽 2 — 맵 가운데(u 0.5)는 1이다.
    texels[0].maxOpticalDepth = 0.0;
    texels[2].maxOpticalDepth = 0.0;
    texels[1].maxOpticalDepth = 2.0;
    texels[3].maxOpticalDepth = 2.0;
    (void)render::SampleVolumetricCloudShadow(view, IntVec2(2, 2), map.worldToLightClip,
                                              map.farDepthKm, map.anchorCm, &depth);
    CHECK(ShadowNear(depth, 1.0, 1e-9));
    CHECK(render::SampleVolumetricCloudShadow(view, IntVec2(3, 2), map.worldToLightClip,
                                              map.farDepthKm, map.anchorCm, &depth) == 1.0);
}

// 하드웨어 정밀도 범위(44.5d절 VC4b5 — 행렬은 단위라 clip이 곧 위치, far 600 km): fp16로 정확한
// 균일 맵은 두 끝이 정확한 값과 같다. 앞 깊이 290·600 km 두 texel 사이 fx 0.001(앞 290.31 km,
// 표본 깊이 290.5 km)에서는 Lower가 −1/256 texel 흔들기의 앞 290 km 값(OD 2⁻⁹ × 500), Upper가
// +1/256 흔들기 앞 291.52 km를 fp16 위 이웃 291.75로 올린 값(표본보다 광원 쪽 — 그림자 없음)이고
// 정확한 값은 그 사이다. 맵 크기가 틀리면 두 끝 모두 1이다.
TEST(Renderer_VolumetricCloudShadowSampleBound) {
    constexpr double FarKm = 600.0;
    constexpr double SampleDepthKm = 290.5;
    constexpr double Extinction = 1.0 / 512.0;
    const Mat4d identity = Mat4d::Identity();
    render::VolumetricCloudShadowTexel texels[2];
    for (render::VolumetricCloudShadowTexel& texel : texels) {
        texel.frontDepthKm = 290.0;
        texel.meanExtinction = Extinction;
        texel.maxOpticalDepth = 100.0;
    }

    const Span<const render::VolumetricCloudShadowTexel> view(texels);
    const IntVec2 size(2, 1);
    const double z = 1.0 - SampleDepthKm / FarKm;
    const Vec3d uniformPosition(0.0, 0.0, z);
    const double uniform =
        render::SampleVolumetricCloudShadow(view, size, identity, FarKm, uniformPosition, nullptr);
    CHECK(ShadowNear(uniform, platform::PlatformMath::Exp(-Extinction * 500.0), 1e-12));
    CHECK(render::SampleVolumetricCloudShadowBound(view, size, identity, FarKm, uniformPosition,
                                                   render::VolumetricCloudShadowBound::Lower) ==
          uniform);
    CHECK(render::SampleVolumetricCloudShadowBound(view, size, identity, FarKm, uniformPosition,
                                                   render::VolumetricCloudShadowBound::Upper) ==
          uniform);

    // texel 좌표 x = (u × 2 − 0.5) = 0.001 → u 0.2505 → clip x −0.499다.
    texels[1].frontDepthKm = 600.0;
    const Vec3d edgePosition(-0.499, 0.0, z);
    const double exact =
        render::SampleVolumetricCloudShadow(view, size, identity, FarKm, edgePosition, nullptr);
    const double lower = render::SampleVolumetricCloudShadowBound(
        view, size, identity, FarKm, edgePosition, render::VolumetricCloudShadowBound::Lower);
    const double upper = render::SampleVolumetricCloudShadowBound(
        view, size, identity, FarKm, edgePosition, render::VolumetricCloudShadowBound::Upper);
    CHECK(ShadowNear(exact, platform::PlatformMath::Exp(-Extinction * 190.0), 1e-9));
    CHECK(ShadowNear(lower, platform::PlatformMath::Exp(-Extinction * 500.0), 1e-12));
    CHECK(upper == 1.0);
    CHECK(lower < exact && exact < upper);

    CHECK(
        render::SampleVolumetricCloudShadowBound(view, IntVec2(3, 1), identity, FarKm, edgePosition,
                                                 render::VolumetricCloudShadowBound::Lower) == 1.0);
}

// 맵을 읽는 쪽 상수(44.5d절 VC4b): 맵이 없는 광원은 단위 행렬·(1, 0, 0, 0)이고, 있으면 그 view
// 카메라 기준 translated → 광원 clip 행렬(기준점 → clip (0, 0)·z 0.5)과 (far km, 표면 강도, 대기
// 강도, 1)이다. 표면 광원 칸(VC4b3)은 맵이 있는 광원 0의 directional 번호, 맵 없는 광원 1은 −1,
// 정점 경로 칸은 −1·0이다.
TEST(Renderer_CloudShadowSamplingConstants) {
    const render::VolumetricCloudLayer layer = ShadowLayer(6360.0, 5.0, 15.0);
    const render::VolumetricCloudSettings settings = ShadowSettingsNoSnap();
    render::RenderLightDesc light = ShadowSun(Vec3d(0.0, 0.0, 1.0));
    light.cloudShadowOnSurfaceStrength = 0.25f;
    light.cloudShadowOnAtmosphereStrength = 0.75f;
    const render::VolumetricCloudShadowMap map =
        render::VolumetricCloudShadowMapOf(layer, light, settings, Vec3d(0.0, 0.0, 100.0), 0);
    const render::VolumetricCloudShadowMap* const maps[render::VolumetricCloudShadowMaxLights] = {
        &map, nullptr};
    const render::RenderLightDesc lights[render::VolumetricCloudShadowMaxLights] = {light, light};
    const Vec3d camera(1000.0, -2000.0, 300.0);
    const int32 directional[render::VolumetricCloudShadowMaxLights] = {3, 1};
    const render::CloudShadowSamplingConstants constants =
        render::ComputeCloudShadowSamplingConstants(maps, lights, directional, 0u, camera);
    CHECK(constants.cloudShadowLights.x == 3.0f && constants.cloudShadowLights.y == -1.0f &&
          constants.cloudShadowLights.z == -1.0f && constants.cloudShadowLights.w == 0.0f);
    CHECK(ShadowNear(constants.cloudShadowSampling0.x, map.farDepthKm, 1e-3));
    CHECK(constants.cloudShadowSampling0.y == 0.25f && constants.cloudShadowSampling0.z == 0.75f &&
          constants.cloudShadowSampling0.w == 1.0f);
    const Vec3d anchor = map.anchorCm - camera;
    const shader::ShaderFloat4x4& toClip = constants.cloudShadowTranslatedToClip0;
    double clip[4] = {};
    for (int column = 0; column < 4; ++column) {
        clip[column] = anchor.x * toClip.m[0][column] + anchor.y * toClip.m[1][column] +
                       anchor.z * toClip.m[2][column] + toClip.m[3][column];
    }

    CHECK(ShadowNear(clip[0], 0.0, 1e-4) && ShadowNear(clip[1], 0.0, 1e-4));
    CHECK(ShadowNear(clip[2], 0.5, 1e-4) && ShadowNear(clip[3], 1.0, 1e-6));

    const shader::ShaderFloat4x4& absent = constants.cloudShadowTranslatedToClip1;
    bool identity = true;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            identity = identity && absent.m[row][column] == (row == column ? 1.0f : 0.0f);
        }
    }

    CHECK(identity);
    CHECK(constants.cloudShadowSampling1.x == 1.0f && constants.cloudShadowSampling1.y == 0.0f &&
          constants.cloudShadowSampling1.z == 0.0f && constants.cloudShadowSampling1.w == 0.0f);
}

// 표면 광원 칸(44.5d절 VC4b3 — UE SetupLightCloudTransmittanceParameters 조건): 맵이 있어도 표면
// 강도가 0이거나 view directional 목록에 없으면(−1) −1이고, 두 광원 모두 조건을 채우면 각자의
// 번호다.
TEST(Renderer_CloudShadowSamplingSurfaceLights) {
    const render::VolumetricCloudLayer layer = ShadowLayer(6360.0, 5.0, 15.0);
    const render::VolumetricCloudSettings settings = ShadowSettingsNoSnap();
    render::RenderLightDesc light = ShadowSun(Vec3d(0.0, 0.0, 1.0));
    light.cloudShadowOnSurfaceStrength = 0.5f;
    const render::VolumetricCloudShadowMap map =
        render::VolumetricCloudShadowMapOf(layer, light, settings, Vec3d(0.0, 0.0, 100.0), 0);
    const render::VolumetricCloudShadowMap* const maps[render::VolumetricCloudShadowMaxLights] = {
        &map, &map};
    const Vec3d camera(0.0, 0.0, 0.0);
    render::RenderLightDesc lights[render::VolumetricCloudShadowMaxLights] = {light, light};
    const int32 both[render::VolumetricCloudShadowMaxLights] = {1, 0};
    render::CloudShadowSamplingConstants constants =
        render::ComputeCloudShadowSamplingConstants(maps, lights, both, 0u, camera);
    CHECK(constants.cloudShadowLights.x == 1.0f && constants.cloudShadowLights.y == 0.0f);
    lights[0].cloudShadowOnSurfaceStrength = 0.0f;
    const int32 missing[render::VolumetricCloudShadowMaxLights] = {1, -1};
    constants = render::ComputeCloudShadowSamplingConstants(maps, lights, missing, 0u, camera);
    CHECK(constants.cloudShadowLights.x == -1.0f && constants.cloudShadowLights.y == -1.0f);
    // 강도 0이어도 맵 상수(표면 강도 칸 0)는 그대로 채운다.
    CHECK(constants.cloudShadowSampling0.w == 1.0f && constants.cloudShadowSampling0.y == 0.0f);
}

// 정점 경로 칸(44.5d절 VC4b3b — UE
// GetCloudShadowmapLightIndex·SelectedForwardDirectionalLightProxy): z는 view directional 번호 0
// 광원이 대기 광원 0(x)이면 0, 아니고 대기 광원 1(y)이면 1, 둘 다 아니면 −1이고(표면 조건을 못 채운
// 광원도 −1), w는 설정의 정점 경로 표지(반투명 1·물 2)다.
// 볼륨 안개의 buffer 배치(44.5d절 VC4b4): 행렬 0·1의 행 넷, sampling0·1, lights 순서다.
TEST(Renderer_CloudShadowSamplingBufferPacksRows) {
    render::CloudShadowSamplingConstants constants;
    for (uint32 row = 0; row < 4; ++row) {
        for (uint32 column = 0; column < 4; ++column) {
            constants.cloudShadowTranslatedToClip0.m[row][column] =
                static_cast<float>(row * 4 + column);
            constants.cloudShadowTranslatedToClip1.m[row][column] =
                static_cast<float>(100 + row * 4 + column);
        }
    }

    constants.cloudShadowSampling0 = shader::ShaderFloat4{200.0f, 201.0f, 202.0f, 203.0f};
    constants.cloudShadowSampling1 = shader::ShaderFloat4{300.0f, 301.0f, 302.0f, 303.0f};
    constants.cloudShadowLights = shader::ShaderFloat4{400.0f, 401.0f, 402.0f, 403.0f};
    constants.skyOpaqueShadow0 = shader::ShaderFloat4{700.0f, 701.0f, 702.0f, 703.0f};
    constants.skyOpaqueShadow1 = shader::ShaderFloat4{800.0f, 801.0f, 802.0f, 803.0f};
    constants.skyOpaqueShadowMapOffset = shader::ShaderFloat4{900.0f, 901.0f, 902.0f, 903.0f};
    render::CloudSkyAoSamplingConstants skyAo;
    for (uint32 row = 0; row < 4; ++row) {
        for (uint32 column = 0; column < 4; ++column) {
            skyAo.cloudSkyAoTranslatedToClip.m[row][column] =
                static_cast<float>(500 + row * 4 + column);
        }
    }

    skyAo.cloudSkyAoSampling = shader::ShaderFloat4{600.0f, 601.0f, 602.0f, 603.0f};
    shader::ShaderFloat4 rows[render::CloudShadowSamplingBufferFloat4Count];
    render::PackCloudShadowSamplingBuffer(constants, skyAo, rows);
    for (uint32 row = 0; row < 4; ++row) {
        const float first = static_cast<float>(row * 4);
        CHECK(rows[row].x == first && rows[row].y == first + 1.0f && rows[row].z == first + 2.0f &&
              rows[row].w == first + 3.0f);
        const shader::ShaderFloat4& second =
            rows[render::CloudShadowSamplingBufferMatrixRows + row];
        CHECK(second.x == 100.0f + first && second.w == 103.0f + first);
    }

    CHECK(rows[render::CloudShadowSamplingBufferSampling].x == 200.0f);
    CHECK(rows[render::CloudShadowSamplingBufferSampling].w == 203.0f);
    CHECK(rows[render::CloudShadowSamplingBufferSampling + 1].y == 301.0f);
    CHECK(rows[render::CloudShadowSamplingBufferLights].z == 402.0f);
    // sky AO 칸(44.5e절 VC5b): 행렬의 행 넷과 표본이 lights 뒤에 온다.
    for (uint32 row = 0; row < 4; ++row) {
        const float first = static_cast<float>(500 + row * 4);
        const shader::ShaderFloat4& value =
            rows[render::CloudShadowSamplingBufferSkyAoMatrix + row];
        CHECK(value.x == first && value.y == first + 1.0f && value.z == first + 2.0f &&
              value.w == first + 3.0f);
    }

    const shader::ShaderFloat4& skyAoRow = rows[render::CloudShadowSamplingBufferSkyAoSampling];
    CHECK(skyAoRow.x == 600.0f && skyAoRow.y == 601.0f && skyAoRow.z == 602.0f &&
          skyAoRow.w == 603.0f);
    // 대기 광원 0·1의 불투명 그림자(53.6절)와 그 투영 차이가 마지막 세 칸이다.
    const shader::ShaderFloat4& opaque0 = rows[render::CloudShadowSamplingBufferSkyOpaque];
    const shader::ShaderFloat4& opaque1 = rows[render::CloudShadowSamplingBufferSkyOpaque + 1];
    CHECK(opaque0.x == 700.0f && opaque0.y == 701.0f && opaque0.z == 702.0f && opaque0.w == 703.0f);
    CHECK(opaque1.x == 800.0f && opaque1.y == 801.0f && opaque1.z == 802.0f && opaque1.w == 803.0f);
    const shader::ShaderFloat4& offset = rows[render::CloudShadowSamplingBufferSkyOpaqueMapOffset];
    CHECK(offset.x == 900.0f && offset.y == 901.0f && offset.z == 902.0f && offset.w == 903.0f);
    CHECK(render::CloudShadowSamplingBufferSkyOpaque + 3 ==
          render::CloudShadowSamplingBufferFloat4Count);
}

TEST(Renderer_CloudShadowSamplingVertexLight) {
    const render::VolumetricCloudLayer layer = ShadowLayer(6360.0, 5.0, 15.0);
    const render::VolumetricCloudSettings settings = ShadowSettingsNoSnap();
    render::RenderLightDesc light = ShadowSun(Vec3d(0.0, 0.0, 1.0));
    light.cloudShadowOnSurfaceStrength = 0.5f;
    const render::VolumetricCloudShadowMap map =
        render::VolumetricCloudShadowMapOf(layer, light, settings, Vec3d(0.0, 0.0, 100.0), 0);
    const render::VolumetricCloudShadowMap* const maps[render::VolumetricCloudShadowMaxLights] = {
        &map, &map};
    const Vec3d camera(0.0, 0.0, 0.0);
    render::RenderLightDesc lights[render::VolumetricCloudShadowMaxLights] = {light, light};
    const int32 first[render::VolumetricCloudShadowMaxLights] = {0, 1};
    render::CloudShadowSamplingConstants constants =
        render::ComputeCloudShadowSamplingConstants(maps, lights, first, 0u, camera);
    CHECK(constants.cloudShadowLights.z == 0.0f && constants.cloudShadowLights.w == 0.0f);
    const int32 second[render::VolumetricCloudShadowMaxLights] = {1, 0};
    constants = render::ComputeCloudShadowSamplingConstants(
        maps, lights, second, render::CloudShadowVertexTranslucent, camera);
    CHECK(constants.cloudShadowLights.z == 1.0f && constants.cloudShadowLights.w == 1.0f);
    const int32 neither[render::VolumetricCloudShadowMaxLights] = {2, 1};
    constants = render::ComputeCloudShadowSamplingConstants(
        maps, lights, neither,
        render::CloudShadowVertexTranslucent | render::CloudShadowVertexWater, camera);
    CHECK(constants.cloudShadowLights.z == -1.0f && constants.cloudShadowLights.w == 3.0f);
    // 번호 0 광원이어도 표면 강도 0이면 표면 칸이 −1이라 대표가 되지 못한다.
    lights[0].cloudShadowOnSurfaceStrength = 0.0f;
    constants = render::ComputeCloudShadowSamplingConstants(maps, lights, first,
                                                            render::CloudShadowVertexWater, camera);
    CHECK(constants.cloudShadowLights.x == -1.0f && constants.cloudShadowLights.z == -1.0f &&
          constants.cloudShadowLights.w == 2.0f);
    // 설정 표지다.
    render::VolumetricCloudSettings vertex;
    CHECK(render::CloudShadowVertexPasses(vertex) == 0u);
    vertex.cloudShadowOnForwardLitTranslucent = true;
    CHECK(render::CloudShadowVertexPasses(vertex) == render::CloudShadowVertexTranslucent);
    vertex.cloudShadowOnForwardLitTranslucent = false;
    vertex.cloudShadowOnSingleLayerWater = true;
    CHECK(render::CloudShadowVertexPasses(vertex) == render::CloudShadowVertexWater);
}

// 구름 sky AO 조건(UE ShouldRenderCloudSkyAO)과 해상도(512 × 배율 버림, 최대 자름)다(44.5e절 VC5).
TEST(Renderer_VolumetricCloudSkyAoWantedAndResolution) {
    render::VolumetricCloudSettings settings;
    render::RenderSkyLightDesc sky = SkyAoLight();
    CHECK(render::VolumetricCloudSkyAoWanted(sky, settings));
    settings.skyAo = false;
    CHECK(!render::VolumetricCloudSkyAoWanted(sky, settings));
    settings.skyAo = true;
    sky.cloudAmbientOcclusion = false;
    CHECK(!render::VolumetricCloudSkyAoWanted(sky, settings));
    sky.cloudAmbientOcclusion = true;
    sky.present = false;
    CHECK(!render::VolumetricCloudSkyAoWanted(sky, settings));
    // 세기 0도 맵을 만든다(UE와 같다 — 값이 0).
    sky.present = true;
    sky.cloudAmbientOcclusionStrength = 0.0f;
    CHECK(render::VolumetricCloudSkyAoWanted(sky, settings));

    CHECK(render::VolumetricCloudSkyAoResolution(sky, settings) == 512);
    sky.cloudAmbientOcclusionMapResolutionScale = 1.3f;
    CHECK(render::VolumetricCloudSkyAoResolution(sky, settings) == 665);
    sky.cloudAmbientOcclusionMapResolutionScale = 0.25f;
    CHECK(render::VolumetricCloudSkyAoResolution(sky, settings) == 128);
    sky.cloudAmbientOcclusionMapResolutionScale = 8.0f;
    CHECK(render::VolumetricCloudSkyAoResolution(sky, settings) == 2048);
    settings.skyAoMaxResolution = 300;
    CHECK(render::VolumetricCloudSkyAoResolution(sky, settings) == 300);
}

// 카메라 바로 아래 기준점의 손 계산 값이다: 기준점은 snap된 원점, d = −Z(|d·Z| > 0.99라 up X — view
// X = X × (−Z) = +Y world, Y = (−Z) × (+Y) = +X world), 광원 위치 z = R(35 km), far 2R, 기준점 clip
// (0, 0, 0.5)·광원 위치 z 1·기준점 아래 R은 z 0, 기준점에서 extent만큼 +Y는 clip x 0.5, +X는 clip y
// 0.5(한 변 4 × extent)다.
TEST(Renderer_VolumetricCloudSkyAoMapZenith) {
    const render::VolumetricCloudLayer layer =
        ShadowLayer(SkyAoPlanetKm, SkyAoBottomKm, SkyAoTopKm);
    render::RenderSkyLightDesc sky = SkyAoLight();
    sky.cloudAmbientOcclusionStrength = 0.7f;
    const render::VolumetricCloudSettings settings;
    const render::VolumetricCloudShadowMap map =
        render::VolumetricCloudSkyAoMapOf(layer, sky, settings, Vec3d(12345.0, -6789.0, 5000.0));
    CHECK(map.resolution == 512 && map.tracingResolution == 512 && map.tracingScale == 1);
    CHECK(map.tracingOffset.x == 0 && map.tracingOffset.y == 0);
    CHECK(map.anchorCm.x == 0.0 && map.anchorCm.y == 0.0 && map.anchorCm.z == 0.0);
    CHECK(ShadowNear(map.traceDirection.z, -1.0, 1e-12));
    CHECK(ShadowNear(map.traceDirection.x, 0.0, 1e-12) &&
          ShadowNear(map.traceDirection.y, 0.0, 1e-12));
    CHECK(ShadowNear(map.lightPositionCm.z, SkyAoDepthRangeKm * ShadowTestKm, 1e-6));
    CHECK(ShadowNear(map.farDepthKm, 2.0 * SkyAoDepthRangeKm, 1e-9));
    CHECK(ShadowNear(map.strength, 0.7, 1e-7) && map.depthBias == 0.0);
    CHECK(map.sampleCount == 10.0);

    const double extentCm = 150.0 * ShadowTestKm;
    const Vec3d anchor = ShadowClip(map.worldToLightClip, Vec3d());
    CHECK(ShadowNear(anchor.x, 0.0, 1e-9) && ShadowNear(anchor.y, 0.0, 1e-9));
    CHECK(ShadowNear(anchor.z, 0.5, 1e-9));
    CHECK(ShadowNear(ShadowClip(map.worldToLightClip, map.lightPositionCm).z, 1.0, 1e-9));
    CHECK(ShadowNear(
        ShadowClip(map.worldToLightClip, Vec3d(0.0, 0.0, -SkyAoDepthRangeKm * ShadowTestKm)).z, 0.0,
        1e-9));
    const Vec3d east = ShadowClip(map.worldToLightClip, Vec3d(0.0, extentCm, 0.0));
    CHECK(ShadowNear(east.x, 0.5, 1e-9) && ShadowNear(east.y, 0.0, 1e-9));
    const Vec3d north = ShadowClip(map.worldToLightClip, Vec3d(extentCm, 0.0, 0.0));
    CHECK(ShadowNear(north.x, 0.0, 1e-9) && ShadowNear(north.y, 0.5, 1e-9));
    // 역행렬이 맞다.
    const Vec4d back = Vec4d(east.x, east.y, east.z, 1.0) * map.lightClipToWorld;
    CHECK(ShadowNear(back.y / back.w, extentCm, 1e-3));
}

// 기준점 snap(성분마다 floor((x + s/2) ÷ s) × s)과 snap 길이 설정, 추적 방향이 층 중심 쪽이다.
TEST(Renderer_VolumetricCloudSkyAoMapSnapping) {
    const render::VolumetricCloudLayer layer =
        ShadowLayer(SkyAoPlanetKm, SkyAoBottomKm, SkyAoTopKm);
    const render::RenderSkyLightDesc sky = SkyAoLight();
    render::VolumetricCloudSettings settings;
    // 카메라 31 km 동쪽: 표면 점 x ≈ 3.1e6 cm는 20 km snap으로 40 km(2.05 → 2), z ≈ −7555 cm는
    // 0이다.
    const Vec3d camera(3.1e6, 0.0, 1000.0);
    render::VolumetricCloudShadowMap map =
        render::VolumetricCloudSkyAoMapOf(layer, sky, settings, camera);
    CHECK(map.anchorCm.x == 4.0e6 && map.anchorCm.y == 0.0 && map.anchorCm.z == 0.0);
    const Vec3d toCenter = (layer.centerKm * ShadowTestKm - map.anchorCm).NormalizedOr(Vec3d());
    CHECK(ShadowNear(Dot(map.traceDirection, toCenter), 1.0, 1e-12));
    const double depthRangeCm = SkyAoDepthRangeKm * ShadowTestKm;
    const Vec3d expectedLight = map.anchorCm - map.traceDirection * depthRangeCm;
    CHECK(ShadowNear((map.lightPositionCm - expectedLight).Length(), 0.0, 1e-6));
    // snap 10 km면 3.1e6 → floor(3.6) × 1e6 = 3e6이고 깊이 범위도 15 + 10 km다.
    settings.skyAoSnapLength = 10.0f;
    map = render::VolumetricCloudSkyAoMapOf(layer, sky, settings, camera);
    CHECK(map.anchorCm.x == 3.0e6 && map.anchorCm.z == 0.0);
    CHECK(ShadowNear(map.farDepthKm, 2.0 * (SkyAoTopKm + 10.0), 1e-9));
    settings.skyAoTraceSampleCount = 3;
    CHECK(render::VolumetricCloudSkyAoMapOf(layer, sky, settings, camera).sampleCount == 3.0);
}

// 균일 층 매질의 가운데 texel은 위에서 똑바로 내려가 광학 깊이 = 세기 × σ × 두께(10 km)다(상수
// 매질 중점 규칙이라 정확 — texel 중심이 반 texel 비켜 곡률 몫만 남는다). 앞 깊이는 near 평면(35
// km) → 꼭대기 20 km + 첫 표본 0.5 km다.
TEST(Renderer_VolumetricCloudSkyAoTexelReference) {
    SkyAoMedium medium;
    medium.layer = ShadowLayer(SkyAoPlanetKm, SkyAoBottomKm, SkyAoTopKm);
    medium.sigma = 0.002;
    render::RenderSkyLightDesc sky = SkyAoLight();
    sky.cloudAmbientOcclusionStrength = 0.7f;
    const render::VolumetricCloudSettings settings;
    const render::VolumetricCloudShadowMap map =
        render::VolumetricCloudSkyAoMapOf(medium.layer, sky, settings, Vec3d());
    const render::VolumetricCloudShadowTexel texel = render::EvaluateVolumetricCloudShadowTexel(
        medium.layer, map, IntVec2(256, 256), SkyAoLayerExtinction, &medium);
    const double strength = static_cast<double>(sky.cloudAmbientOcclusionStrength);
    const double analytic = strength * medium.sigma * (SkyAoTopKm - SkyAoBottomKm) * 1000.0;
    CHECK(ShadowNear(texel.maxOpticalDepth, analytic, analytic * 1e-3));
    CHECK(ShadowNear(texel.meanExtinction, strength * medium.sigma, 1e-12));
    CHECK(ShadowNear(texel.frontDepthKm, SkyAoDepthRangeKm - SkyAoTopKm + 0.5, 1e-3));
    // 세기 0이면 값이 0이다(맵은 만든다).
    sky.cloudAmbientOcclusionStrength = 0.0f;
    const render::VolumetricCloudShadowMap none =
        render::VolumetricCloudSkyAoMapOf(medium.layer, sky, settings, Vec3d());
    const render::VolumetricCloudShadowTexel zero = render::EvaluateVolumetricCloudShadowTexel(
        medium.layer, none, IntVec2(256, 256), SkyAoLayerExtinction, &medium);
    CHECK(zero.maxOpticalDepth == 0.0 && zero.meanExtinction == 0.0);
}

// 필터 방향(UE UniformSampleHemisphere(U ÷ 4, (1 − a) + a × V ÷ 4), U·V = 0.125 + 번호)의 손
// 값이다.
TEST(Renderer_VolumetricCloudSkyAoFilterDirections) {
    constexpr double TwoPi = 6.283185307179586;
    const double fractions[] = {0.03125, 0.28125, 0.53125, 0.78125};
    for (uint32 u = 0; u < 4; ++u) {
        for (uint32 v = 0; v < 4; ++v) {
            const Vec3d direction = render::VolumetricCloudSkyAoFilterDirection(u * 4 + v, 1.0);
            const double cosTheta = fractions[v];
            const double sinTheta = platform::PlatformMath::Sqrt(1.0 - cosTheta * cosTheta);
            const double phi = TwoPi * fractions[u];
            CHECK(ShadowNear(direction.z, cosTheta, 1e-12));
            CHECK(ShadowNear(direction.x, sinTheta * platform::PlatformMath::Cos(phi), 1e-12));
            CHECK(ShadowNear(direction.y, sinTheta * platform::PlatformMath::Sin(phi), 1e-12));
            // aperture 0은 바로 위, 0.05는 cos = 0.95 + 0.05 × 비율이다.
            const Vec3d up = render::VolumetricCloudSkyAoFilterDirection(u * 4 + v, 0.0);
            CHECK(up.x == 0.0 && up.y == 0.0 && up.z == 1.0);
            CHECK(ShadowNear(render::VolumetricCloudSkyAoFilterDirection(u * 4 + v, 0.05).z,
                             0.95 + 0.05 * cosTheta, 1e-12));
        }
    }

    const Vec3d outside = render::VolumetricCloudSkyAoFilterDirection(16, 1.0);
    CHECK(outside.x == 0.0 && outside.y == 0.0 && outside.z == 1.0);
}

// 필터 texel이다: aperture 0은 가운데 texel 그대로, 균일 맵은 그대로, 반은 비고 반은 짙은 맵의 경계
// texel은 방향마다 x 오프셋(층 바닥 고도 ÷ (반지름 ÷ 해상도) × tanθ cos φ texel)으로 짙은 쪽 몫을
// 섞은 투과율 평균이다(손으로 쓴 방향 식). 투과율 합이 0이면 100이다.
TEST(Renderer_VolumetricCloudSkyAoFilterTexel) {
    const render::VolumetricCloudLayer layer =
        ShadowLayer(SkyAoPlanetKm, SkyAoBottomKm, SkyAoTopKm);
    render::RenderSkyLightDesc sky = SkyAoLight();
    constexpr int32 Size = 64;
    render::VolumetricCloudShadowTexel texels[Size * Size];
    for (int32 y = 0; y < Size; ++y) {
        for (int32 x = 0; x < Size; ++x) {
            texels[y * Size + x] = SkyAoTexel(1.0 + 0.01 * x, 0.001 * y, 0.05 * (x + y));
        }
    }

    const Span<const render::VolumetricCloudShadowTexel> view(texels, Size * Size);
    sky.cloudAmbientOcclusionApertureScale = 0.0f;
    const render::VolumetricCloudShadowTexel center = render::FilterVolumetricCloudSkyAoTexel(
        view, IntVec2(Size, Size), IntVec2(3, 5), layer, sky);
    const render::VolumetricCloudShadowTexel& source = texels[5 * Size + 3];
    CHECK(ShadowNear(center.frontDepthKm, source.frontDepthKm, 1e-12));
    CHECK(ShadowNear(center.meanExtinction, source.meanExtinction, 1e-12));
    CHECK(ShadowNear(center.maxOpticalDepth, source.maxOpticalDepth, 1e-12));

    for (render::VolumetricCloudShadowTexel& texel : texels) {
        texel = SkyAoTexel(12.0, 0.003, 1.5);
    }

    sky.cloudAmbientOcclusionApertureScale = 1.0f;
    const render::VolumetricCloudShadowTexel uniform = render::FilterVolumetricCloudSkyAoTexel(
        view, IntVec2(Size, Size), IntVec2(20, 40), layer, sky);
    CHECK(ShadowNear(uniform.frontDepthKm, 12.0, 1e-12));
    CHECK(ShadowNear(uniform.meanExtinction, 0.003, 1e-12));
    CHECK(ShadowNear(uniform.maxOpticalDepth, 1.5, 1e-12));

    // x ≥ 32는 광학 깊이 5, 나머지는 0이다. 반지름 150 km·해상도 64면 texel 세계 크기 234375 cm,
    // 바닥 고도 5 km면 오프셋 = 2.1333 × tanθ texel이다. aperture 0.05면 tanθ ≤ 0.33이라 x 31
    // texel의 표본은 31–32 사이(짙은 쪽 몫 = max(0, 오프셋))이고 x 10·50은 한쪽만 읽는다.
    for (int32 y = 0; y < Size; ++y) {
        for (int32 x = 0; x < Size; ++x) {
            texels[y * Size + x] = SkyAoTexel(2.0, 0.0, x >= Size / 2 ? 5.0 : 0.0);
        }
    }

    sky.cloudAmbientOcclusionApertureScale = 0.05f;
    const double offsetScale = SkyAoBottomKm * ShadowTestKm / (150.0 * ShadowTestKm / Size);
    // 원뿔 크기는 float 값 그대로다(0.05f).
    const double aperture = static_cast<double>(sky.cloudAmbientOcclusionApertureScale);
    constexpr double TwoPi = 6.283185307179586;
    double transmittance = 0.0;
    for (uint32 u = 0; u < 4; ++u) {
        for (uint32 v = 0; v < 4; ++v) {
            const double cosTheta = (1.0 - aperture) + aperture * (0.125 + v) / 4.0;
            const double tanTheta =
                platform::PlatformMath::Sqrt(1.0 - cosTheta * cosTheta) / cosTheta;
            const double dx =
                offsetScale * tanTheta * platform::PlatformMath::Cos(TwoPi * (0.125 + u) / 4.0);
            transmittance += platform::PlatformMath::Exp(-5.0 * math::Max(0.0, dx));
        }
    }

    const double expected = -platform::PlatformMath::Log(transmittance / 16.0);
    const render::VolumetricCloudShadowTexel edge = render::FilterVolumetricCloudSkyAoTexel(
        view, IntVec2(Size, Size), IntVec2(31, 31), layer, sky);
    CHECK(ShadowNear(edge.maxOpticalDepth, expected, 1e-9));
    CHECK(edge.maxOpticalDepth > 0.0 && edge.maxOpticalDepth < 5.0);
    CHECK(ShadowNear(edge.frontDepthKm, 2.0, 1e-12));
    CHECK(render::FilterVolumetricCloudSkyAoTexel(view, IntVec2(Size, Size), IntVec2(10, 31), layer,
                                                  sky)
              .maxOpticalDepth == 0.0);
    CHECK(ShadowNear(render::FilterVolumetricCloudSkyAoTexel(view, IntVec2(Size, Size),
                                                             IntVec2(50, 31), layer, sky)
                         .maxOpticalDepth,
                     5.0, 1e-12));

    // 모든 방향이 불투명(exp 아래넘침)이면 100이다.
    for (render::VolumetricCloudShadowTexel& texel : texels) {
        texel = SkyAoTexel(2.0, 0.0, 1.0e6);
    }

    CHECK(render::FilterVolumetricCloudSkyAoTexel(view, IntVec2(Size, Size), IntVec2(8, 8), layer,
                                                  sky)
              .maxOpticalDepth == render::VolumetricCloudSkyAoOpaqueOpticalDepth);
    // 크기가 틀리면 빈 texel이다.
    CHECK(render::FilterVolumetricCloudSkyAoTexel(view, IntVec2(Size + 1, Size), IntVec2(8, 8),
                                                  layer, sky)
              .maxOpticalDepth == 0.0);
}

// sky light 구름 sky AO 값 검사(UE ClampMin·ClampMax)다.
// sky AO 표본 상수(44.5e절 VC5b — 공유 slot CloudSkyAoSampling): 맵이 없으면 단위 행렬·(1, 0, 0,
// 0)이고, 있으면 view 카메라 기준 translated → sky AO clip 행렬과 (far km, 1, 0, 0)이다(세기는 싣지
// 않는다).
TEST(Renderer_CloudSkyAoSamplingConstants) {
    const render::CloudSkyAoSamplingConstants none =
        render::ComputeCloudSkyAoSamplingConstants(nullptr, Vec3d(1.0, 2.0, 3.0));
    for (uint32 row = 0; row < 4; ++row) {
        for (uint32 column = 0; column < 4; ++column) {
            CHECK(none.cloudSkyAoTranslatedToClip.m[row][column] == (row == column ? 1.0f : 0.0f));
        }
    }

    CHECK(none.cloudSkyAoSampling.x == 1.0f && none.cloudSkyAoSampling.y == 0.0f &&
          none.cloudSkyAoSampling.z == 0.0f && none.cloudSkyAoSampling.w == 0.0f);

    const render::VolumetricCloudLayer layer =
        ShadowLayer(SkyAoPlanetKm, SkyAoBottomKm, SkyAoTopKm);
    render::RenderSkyLightDesc sky = SkyAoLight();
    sky.cloudAmbientOcclusionStrength = 0.3f;
    const Vec3d cameraCm(40000.0, -25000.0, 9000.0);
    const render::VolumetricCloudShadowMap map =
        render::VolumetricCloudSkyAoMapOf(layer, sky, render::VolumetricCloudSettings{}, cameraCm);
    const render::CloudSkyAoSamplingConstants some =
        render::ComputeCloudSkyAoSamplingConstants(&map, cameraCm);
    const Mat4d expected = render::VolumetricCloudShadowTranslatedToClip(map, cameraCm);
    for (uint32 row = 0; row < 4; ++row) {
        for (uint32 column = 0; column < 4; ++column) {
            CHECK(some.cloudSkyAoTranslatedToClip.m[row][column] ==
                  static_cast<float>(expected.At(row, column)));
        }
    }

    CHECK(some.cloudSkyAoSampling.x == static_cast<float>(map.farDepthKm));
    CHECK(some.cloudSkyAoSampling.y == 1.0f && some.cloudSkyAoSampling.z == 0.0f &&
          some.cloudSkyAoSampling.w == 0.0f);
}

// sky AO 필터 CS 상수(44.5e절 VC5b): (해상도, 1 ÷ (texel 세계 크기 × 해상도), 층 바닥 고도 cm,
// aperture)이고, 그 값으로 접은 uv 오프셋이 CPU 참조 식(오프셋 ÷ texel 세계 크기 ÷ 해상도)과 같다.
TEST(Renderer_VolumetricCloudSkyAoFilterConstants) {
    const render::VolumetricCloudLayer layer =
        ShadowLayer(SkyAoPlanetKm, SkyAoBottomKm, SkyAoTopKm);
    render::RenderSkyLightDesc sky = SkyAoLight();
    sky.cloudAmbientOcclusionExtentKm = 120.0f;
    sky.cloudAmbientOcclusionApertureScale = 0.25f;
    constexpr uint32 Resolution = 384;
    const render::VolumetricCloudSkyAoFilterConstants constants =
        render::ComputeVolumetricCloudSkyAoFilterConstants(layer, sky, Resolution);
    const double extentCm = 120.0 * ShadowTestKm;
    const double texelWorld = extentCm / static_cast<double>(Resolution);
    CHECK(constants.skyAoFilter.x == static_cast<float>(Resolution));
    CHECK(constants.skyAoFilter.y ==
          static_cast<float>(1.0 / (texelWorld * static_cast<double>(Resolution))));
    CHECK(constants.skyAoFilter.z == static_cast<float>(SkyAoBottomKm * ShadowTestKm));
    CHECK(constants.skyAoFilter.w == 0.25f);
    const double cosTheta = 0.8;
    const double reference =
        SkyAoBottomKm * ShadowTestKm / cosTheta / texelWorld / static_cast<double>(Resolution);
    const double folded = static_cast<double>(constants.skyAoFilter.z) / cosTheta *
                          static_cast<double>(constants.skyAoFilter.y);
    CHECK(ShadowNear(folded, reference, reference * 1e-6));
    // 해상도 0(맵 없음)은 모두 0이다(0으로 나누지 않는다).
    const render::VolumetricCloudSkyAoFilterConstants none =
        render::ComputeVolumetricCloudSkyAoFilterConstants(layer, sky, 0);
    CHECK(none.skyAoFilter.x == 0.0f && none.skyAoFilter.y == 0.0f && none.skyAoFilter.z == 0.0f &&
          none.skyAoFilter.w == 0.0f);
}

TEST(Renderer_SkyLightCloudAoValidation) {
    render::RenderSkyLightDesc sky = SkyAoLight();
    CHECK(render::RenderLightTable::ValidateSkyLightCloudAo(sky) == nullptr);
    const float nan = platform::PlatformMath::QuietNaN<float>();
    sky.cloudAmbientOcclusionStrength = -0.1f;
    CHECK(render::RenderLightTable::ValidateSkyLightCloudAo(sky) != nullptr);
    sky.cloudAmbientOcclusionStrength = nan;
    CHECK(render::RenderLightTable::ValidateSkyLightCloudAo(sky) != nullptr);
    sky = SkyAoLight();
    sky.cloudAmbientOcclusionExtentKm = 0.5f;
    CHECK(render::RenderLightTable::ValidateSkyLightCloudAo(sky) != nullptr);
    sky = SkyAoLight();
    sky.cloudAmbientOcclusionMapResolutionScale = 0.2f;
    CHECK(render::RenderLightTable::ValidateSkyLightCloudAo(sky) != nullptr);
    sky = SkyAoLight();
    sky.cloudAmbientOcclusionApertureScale = 1.01f;
    CHECK(render::RenderLightTable::ValidateSkyLightCloudAo(sky) != nullptr);
    sky.cloudAmbientOcclusionApertureScale = -0.01f;
    CHECK(render::RenderLightTable::ValidateSkyLightCloudAo(sky) != nullptr);
    // 꺼져 있어도 값은 본다.
    sky.cloudAmbientOcclusion = false;
    CHECK(render::RenderLightTable::ValidateSkyLightCloudAo(sky) != nullptr);
    sky.cloudAmbientOcclusionApertureScale = 1.0f;
    sky.cloudAmbientOcclusionExtentKm = 1.0f;
    sky.cloudAmbientOcclusionMapResolutionScale = 0.25f;
    sky.cloudAmbientOcclusionStrength = 0.0f;
    CHECK(render::RenderLightTable::ValidateSkyLightCloudAo(sky) == nullptr);
}

} // namespace rocks::test
