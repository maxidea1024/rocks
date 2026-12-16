#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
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
    shader::ShaderFloat4 rows[render::CloudShadowSamplingBufferFloat4Count];
    render::PackCloudShadowSamplingBuffer(constants, rows);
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
    CHECK(render::CloudShadowSamplingBufferLights + 1 ==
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

} // namespace rocks::test
