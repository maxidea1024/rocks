#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RenderView.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/TranslucentShadows.h>
#include <ShaderCore/ShaderParameterTypes.h>
#include <TestSupport/Test.h>

// RS3a CPU 그림자 설정 시험이다(Docs/Design/Renderer 26.3–26.5·26.8절): UE CSM 분할 값(Movable
// 기본), 전환·마지막 단 FadePlane, 단 구가 단 frustum 꼭짓점을 담음, subject 깊이 범위, 4 texel
// snap 불변, 행렬과 CPU clip 식 일치(세 종류), spot 원뿔 경계 구 near·far, local 해상도(2의
// 거듭제곱·border·배율 앞뒤·fade), bias 값, caster 판정 보수성, atlas 배치(겹침
// 없음·강등·생략·point 면 묶음).
using namespace rocks;

namespace shadow_setup_tests_file {

using render::CsmCascade;
using render::RenderLightDesc;
using render::ShadowSettings;
using render::ShadowViewKind;
using render::ShadowViewSetup;

namespace {

constexpr double Tolerance = 1e-6;

SystemAllocator& Allocator_() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

render::RenderView PerspectiveView(const Vec3d& location, double yaw,
                                   double pitch = -10.0) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.cameraLocation = location;
    desc.cameraRotation = Rotator<double>(pitch, yaw, 0.0);
    desc.renderSize = IntVec2(1280, 720);
    desc.bufferSize = IntVec2(1280, 720);
    desc.nearPlane = 10.0;
    return render::MakeRenderView(desc).Value();
}

RenderLightDesc Sun() noexcept {
    RenderLightDesc light;
    light.kind = render::RenderLightKind::Directional;
    // 광원 쪽(빛이 나아가는 방향의 반대) — 위·앞에서 비춘다.
    light.direction = Vec3d(-0.4, 0.2, 0.8).TryNormalize().Value();
    const Vec3d helper(0.0, 0.0, 1.0);
    light.tangent =
        (helper - light.direction * Dot(helper, light.direction)).TryNormalize().Value();
    light.castShadows = true;
    return light;
}

RenderLightDesc LocalLight(render::RenderLightKind kind) noexcept {
    RenderLightDesc light;
    light.kind = kind;
    light.position = Vec3d(500.0, 200.0, 300.0);
    light.direction = Vec3d(0.0, 0.0, 1.0);
    light.tangent = Vec3d(1.0, 0.0, 0.0);
    light.attenuationRadius = 1500.0;
    light.castShadows = true;
    if (kind == render::RenderLightKind::Spot) {
        light.cosOuterCone = static_cast<float>(math::Cos(math::Pi<double> / 5.0));
        light.invCosConeDifference = 10.0f;
    }

    return light;
}

bool Near(double value, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(value - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

// 행렬(행 벡터, translated)과 CPU 식이 같은 clip을 낸다.
void CheckMatrixMatches(const ShadowViewSetup& setup, const Vec3d& camera) noexcept {
    const Mat4d matrix = render::TranslatedWorldToShadowClip(setup, camera);
    const Vec3d points[] = {setup.origin + setup.axisZ * 300.0,
                            setup.origin + setup.axisX * 120.0 + setup.axisZ * 700.0,
                            setup.origin - setup.axisY * 250.0 + setup.axisZ * 40.0,
                            Vec3d(10.0, -20.0, 30.0)};
    for (const Vec3d& point : points) {
        const Vec3d translated = point - camera;
        const Vector4<double> viaMatrix =
            Vector4<double>(translated.x, translated.y, translated.z, 1.0) * matrix;
        const Vector4<double> direct = render::ShadowClipOf(setup, point);
        CHECK(Near(viaMatrix.x, direct.x, 1e-9) && Near(viaMatrix.y, direct.y, 1e-9) &&
              Near(viaMatrix.z, direct.z, 1e-9) && Near(viaMatrix.w, direct.w, 1e-9));
    }
}

} // namespace

// UE GetSplitDistance(Movable 기본 4단·exponent 3·40000): 가중 1, 3, 9, 27 — 누적 1/40, 4/40,
// 13/40, 1.
TEST(ShadowSetup_CsmSplitsMatchUe) {
    const double nearPlane = 10.0;
    const double distance = 40000.0;
    const double expected[] = {0.0, 1.0 / 40.0, 4.0 / 40.0, 13.0 / 40.0, 1.0};
    for (uint32 index = 0; index <= 4; ++index) {
        CHECK(Near(render::CsmSplitDistance(nearPlane, distance, 3.0, 4, index),
                   nearPlane + expected[index] * (distance - nearPlane)));
    }

    const render::RenderView view = PerspectiveView(Vec3d(100.0, -50.0, 200.0), 30.0);
    const RenderLightDesc sun = Sun();
    const ShadowSettings settings;
    CsmCascade cascades[render::MaxShadowCascades];
    REQUIRE(render::ComputeCsmCascades(view, sun, settings, cascades) == 4);
    for (uint32 index = 0; index < 4; ++index) {
        const CsmCascade& cascade = cascades[index];
        const double split = render::CsmSplitDistance(10.0, 40000.0, 3.0, 4, index + 1);
        const double length = split - render::CsmSplitDistance(10.0, 40000.0, 3.0, 4, index);
        // 전환 폭 = 길이 × 0.1(기본 fraction) × 1(transition scale).
        CHECK(Near(cascade.fadeLength, length * 0.1));
        if (index < 3) {
            CHECK(Near(cascade.splitFar, split + length * 0.1) && Near(cascade.fadePlane, split));
        } else {
            CHECK(Near(cascade.splitFar, split) && Near(cascade.fadePlane, split - length * 0.1));
        }

        // 단 구는 단 frustum 꼭짓점 여덟을 담는다(반지름은 정수로 올림).
        CHECK(cascade.radius == math::Ceil(cascade.radius));
        const double tanX = 1.0 / view.invTanHalfFov[0];
        const double tanY = 1.0 / view.invTanHalfFov[1];
        for (const double depth : {cascade.splitNear, cascade.splitFar}) {
            for (const double sx : {-1.0, 1.0}) {
                for (const double sy : {-1.0, 1.0}) {
                    const Vec3d corner = view.cameraLocation +
                                         view.viewToTranslatedWorld.TransformVector(
                                             Vec3d(sx * depth * tanX, sy * depth * tanY, depth));
                    CHECK((corner - cascade.center).Length() <= cascade.radius + 1e-6);
                }
            }
        }
    }

    // 직교 view·단 0은 CSM이 없다.
    render::ViewDesc ortho;
    ortho.id = render::ViewId{SlotHandle{1, 1}};
    ortho.projection = render::ViewProjection::Orthographic;
    ortho.orthoWidth = 1000.0;
    ortho.renderSize = IntVec2(64, 64);
    ortho.bufferSize = IntVec2(64, 64);
    CHECK(render::ComputeCsmCascades(render::MakeRenderView(ortho).Value(), sun, settings,
                                     cascades) == 0);
    RenderLightDesc none = sun;
    none.dynamicShadowCascades = 0;
    CHECK(render::ComputeCsmCascades(view, none, settings, cascades) == 0);
}

// 구름·대기가 마지막 단을 읽으면(castShadowsOnClouds나 castShadowsOnAtmosphere(53.6절)와
// atmosphereSampleLightShadowmap) 마지막 단의 구는
// 첫 단 near부터 잡는다(UE DirectionalLightComponent.cpp:996–1008 — Renderer 44.5d절 VC4b2): 단
// 하나 (near부터 거리까지)의 구와 같다. split·fade 값과 다른 단은 그대로이고, 설정을 끄면 확장하지
// 않는다. 좁은 FOV(20°) view라 마지막 단만의 구가 카메라 쪽을 담지 못해 확장한 구가 더 크다(넓은
// FOV에서는 마지막 단의 구가 이미 카메라를 담아 둘이 같다).
TEST(ShadowSetup_CloudCascadeNearOverride) {
    render::ViewDesc narrow;
    narrow.id = render::ViewId{SlotHandle{0, 1}};
    narrow.cameraLocation = Vec3d(100.0, -50.0, 200.0);
    narrow.cameraRotation = Rotator<double>(-10.0, 30.0, 0.0);
    narrow.renderSize = IntVec2(1280, 720);
    narrow.bufferSize = IntVec2(1280, 720);
    narrow.nearPlane = 10.0;
    narrow.horizontalFov = math::DegreesToRadians(20.0);
    const render::RenderView view = render::MakeRenderView(narrow).Value();
    const RenderLightDesc sun = Sun();
    const ShadowSettings settings;
    CsmCascade plain[render::MaxShadowCascades];
    REQUIRE(render::ComputeCsmCascades(view, sun, settings, plain) == 4);
    RenderLightDesc clouds = sun;
    clouds.castShadowsOnClouds = true;
    CsmCascade extended[render::MaxShadowCascades];
    REQUIRE(render::ComputeCsmCascades(view, clouds, settings, extended) == 4);
    RenderLightDesc single = sun;
    single.dynamicShadowCascades = 1;
    CsmCascade whole[render::MaxShadowCascades];
    REQUIRE(render::ComputeCsmCascades(view, single, settings, whole) == 1);
    for (uint32 index = 0; index < 4; ++index) {
        const CsmCascade& before = plain[index];
        const CsmCascade& after = extended[index];
        CHECK(before.splitNear == after.splitNear && before.splitFar == after.splitFar &&
              before.fadePlane == after.fadePlane && before.fadeLength == after.fadeLength);
        if (index < 3) {
            CHECK(before.center == after.center && before.radius == after.radius);
        }
    }

    CHECK((extended[3].center - whole[0].center).Length() <= 1e-6 &&
          extended[3].radius == whole[0].radius);
    CHECK(extended[3].radius > plain[3].radius);

    RenderLightDesc atmosphere = sun;
    atmosphere.castShadowsOnAtmosphere = true;
    CsmCascade sky[render::MaxShadowCascades];
    REQUIRE(render::ComputeCsmCascades(view, atmosphere, settings, sky) == 4);
    CHECK(sky[3].center == extended[3].center && sky[3].radius == extended[3].radius);

    ShadowSettings off;
    off.atmosphereSampleLightShadowmap = false;
    CsmCascade disabled[render::MaxShadowCascades];
    REQUIRE(render::ComputeCsmCascades(view, clouds, off, disabled) == 4);
    CHECK(disabled[3].center == plain[3].center && disabled[3].radius == plain[3].radius);
    REQUIRE(render::ComputeCsmCascades(view, atmosphere, off, disabled) == 4);
    CHECK(disabled[3].center == plain[3].center && disabled[3].radius == plain[3].radius);
}

// 그림자 거리 fade(UE GetDirectionalLightDistanceFadeParameters — 44.5d절 VC4b2): far = 거리 ×
// clamp(distanceScale, 0, 2), near = far × (1 − 비율), 배율 1 ÷ max(far − near, 1e-4), 오프셋
// −near × 배율이다. 단 수 설정 0이면 far 0이다.
TEST(ShadowSetup_DistanceFadeMatchesUe) {
    RenderLightDesc sun = Sun();
    ShadowSettings settings;
    render::ShadowDistanceFade fade = render::ComputeShadowDistanceFade(sun, settings);
    // 비율은 float 0.1이라 상대 1e-6 안이다.
    CHECK(Near(fade.scale * 4000.0, 1.0, 1e-6) && Near(fade.offset, -9.0, 1e-5));
    settings.distanceScale = 0.5f;
    fade = render::ComputeShadowDistanceFade(sun, settings);
    CHECK(Near(fade.scale * 2000.0, 1.0, 1e-6) && Near(fade.offset, -9.0, 1e-5));
    settings.distanceScale = 3.0f;
    fade = render::ComputeShadowDistanceFade(sun, settings);
    CHECK(Near(fade.scale * 8000.0, 1.0, 1e-6) && Near(fade.offset, -9.0, 1e-5));
    settings.distanceScale = 1.0f;
    sun.shadowDistanceFadeoutFraction = 0.0f;
    fade = render::ComputeShadowDistanceFade(sun, settings);
    CHECK(Near(fade.scale, 1.0e4, 1e-6) && Near(fade.offset / -4.0e8, 1.0, 1e-9));
    settings.csmMaxCascades = 0;
    fade = render::ComputeShadowDistanceFade(sun, settings);
    CHECK(Near(fade.scale, 1.0e4, 1e-6) && fade.offset == 0.0);
}

// CSM 그림자 view: 해상도(2048 − 2·border), subject 깊이 ±max(R, 5000), bias UE 식, 4 texel snap
// 불변, 행렬 = CPU 식.
TEST(ShadowSetup_CascadeProjection) {
    const render::RenderView view = PerspectiveView(Vec3d(0.0, 0.0, 0.0), 0.0);
    const RenderLightDesc sun = Sun();
    const ShadowSettings settings;
    CsmCascade cascades[render::MaxShadowCascades];
    REQUIRE(render::ComputeCsmCascades(view, sun, settings, cascades) == 4);
    const ShadowViewSetup nearest = render::MakeCascadeShadow(sun, 3, 0, 0, cascades[0], settings);
    CHECK(nearest.kind == ShadowViewKind::Cascade && nearest.lightRow == 3);
    CHECK(nearest.tileResolution == 2048 &&
          nearest.innerResolution == 2048 - 2 * render::ShadowBorder);
    CHECK(nearest.depthRange == math::Max(cascades[0].radius, render::ShadowMinDepthRange));
    // bias = 10/(2·depthRange)를 world texel(R/inner) 쪽으로 1만큼 보간 × 0.5.
    const double baseBias = 10.0 / (2.0 * nearest.depthRange);
    const double bias = baseBias * (cascades[0].radius / nearest.innerResolution) * 0.5;
    CHECK(Near(nearest.depthBias, bias, 1e-5));
    CHECK(Near(nearest.slopeBias, bias * 3.0 * 0.5, 1e-5) && nearest.maxSlopeBias == 1.0f);
    CheckMatrixMatches(nearest, view.cameraLocation);

    // 단 중심을 snap 격자보다 작게 옮기면 투영 원점의 광원 평면 성분이 같다(떨림 없음).
    const double step =
        2.0 * render::ShadowSnapTexels * cascades[0].radius / nearest.innerResolution;
    CsmCascade moved = cascades[0];
    const double base = Dot(moved.center, nearest.axisX);
    const double into = base - math::Floor(base / step) * step;
    moved.center = moved.center + nearest.axisX * ((step - into) * 0.5);
    const ShadowViewSetup shifted = render::MakeCascadeShadow(sun, 3, 0, 0, moved, settings);
    CHECK(Near(Dot(shifted.origin, nearest.axisX), Dot(nearest.origin, nearest.axisX), 1e-9));
    CHECK(Near(Dot(shifted.origin, nearest.axisY), Dot(nearest.origin, nearest.axisY), 1e-9));
}

// VoxelSun 그림자 view(36.6e절 BW5e): 창 외접구 반폭, 깊이 ±max(R, 5000), 기본 설정 타일 512(2R ÷
// voxel × 2 + 2·border를 올림), bias 0, texel snap, 창 꼭짓점이 snap 여유 안, 행렬 = CPU 식, 배치된
// view의 안쪽 clip 사상(타일 clip × tile ÷ inner).
TEST(ShadowSetup_VoxelSunProjection) {
    const RenderLightDesc sun = Sun();
    const render::VoxelConeTracingSettings voxels;
    const Vec3d camera(1234.0, -567.0, 89.0);
    for (uint32 level = 0; level < voxels.levels; ++level) {
        const ShadowViewSetup setup = render::MakeVoxelSunShadow(sun, 2, 1, level, voxels, camera);
        CHECK(setup.kind == ShadowViewKind::VoxelSun && setup.lightRow == 2 &&
              setup.viewIndex == 1 && setup.index == level);
        const double pageSize = render::VoxelPageSizeOfLevel(voxels, level);
        const double window = voxels.pagesPerAxis * pageSize;
        const IntVec3 page = render::VoxelPageOf(voxels, level, camera);
        const int32 half = static_cast<int32>(voxels.pagesPerAxis / 2);
        const Vec3d windowMin((page.x - half) * pageSize, (page.y - half) * pageSize,
                              (page.z - half) * pageSize);
        CHECK(Near(setup.halfWidth, window * math::Sqrt(3.0) * 0.5));
        CHECK(Near(setup.depthRange, math::Max(setup.halfWidth, render::ShadowMinDepthRange)));
        CHECK(setup.tileResolution == 512 &&
              setup.innerResolution == 512 - 2 * render::ShadowBorder);
        CHECK(setup.depthBias == 0.0f && setup.slopeBias == 0.0f);
        const double step = 2.0 * setup.halfWidth / setup.innerResolution;
        const double snappedX = Dot(setup.origin, setup.axisX) / step;
        const double snappedY = Dot(setup.origin, setup.axisY) / step;
        CHECK(math::Abs(snappedX - math::Floor(snappedX + 0.5)) < 1e-6);
        CHECK(math::Abs(snappedY - math::Floor(snappedY + 0.5)) < 1e-6);
        CheckMatrixMatches(setup, camera);
        // 창 꼭짓점 여덟은 안쪽 영역 + snap 1 texel 안, 깊이 [0, 1] 안이다.
        const double scale = static_cast<double>(setup.innerResolution) / setup.tileResolution;
        const double limit = (setup.halfWidth + step) / setup.halfWidth * scale;
        for (uint32 corner = 0; corner < 8; ++corner) {
            const Vec3d point = windowMin + Vec3d((corner & 1) != 0 ? window : 0.0,
                                                  (corner & 2) != 0 ? window : 0.0,
                                                  (corner & 4) != 0 ? window : 0.0);
            const Vector4<double> clip = render::ShadowClipOf(setup, point);
            CHECK(math::Abs(clip.x) <= limit && math::Abs(clip.y) <= limit);
            CHECK(clip.z >= 0.0 && clip.z <= 1.0);
        }
    }

    ShadowViewSetup placed = render::MakeVoxelSunShadow(sun, 0, 0, 0, voxels, camera);
    CHECK(render::MakeVoxelSunLevel(placed, camera).resolution == 0);
    placed.placed = true;
    placed.atlasX = 1024;
    placed.atlasY = 512;
    const render::VoxelSunLevel level = render::MakeVoxelSunLevel(placed, camera);
    CHECK(level.innerX == 1024 + render::ShadowBorder &&
          level.innerY == 512 + render::ShadowBorder);
    CHECK(level.resolution == placed.innerResolution);
    CHECK(Near(level.texelSize, 2.0 * placed.halfWidth / placed.innerResolution));
    const double stretch = static_cast<double>(placed.tileResolution) / placed.innerResolution;
    const Vec3d point =
        placed.origin + placed.axisX * 700.0 - placed.axisY * 300.0 + placed.axisZ * 150.0;
    const Vec3d translated = point - camera;
    const Vector4<double> inner =
        Vector4<double>(translated.x, translated.y, translated.z, 1.0) * level.toClip;
    const Vector4<double> direct = render::ShadowClipOf(placed, point);
    CHECK(Near(inner.x, direct.x * stretch, 1e-9) && Near(inner.y, direct.y * stretch, 1e-9) &&
          Near(inner.z, direct.z, 1e-9));
}

// spot·point: 원뿔 경계 구의 near·far(UE ComputeBoundingSphereForCone), point 면 축, 행렬 = CPU 식,
// bias(spot 식 — 0.1 상한).
TEST(ShadowSetup_LocalProjections) {
    const ShadowSettings settings;
    const RenderLightDesc spot = LocalLight(render::RenderLightKind::Spot);
    const ShadowViewSetup spotSetup = render::MakeSpotShadow(spot, 1, 504, 1.0f, settings);
    const double cosOuter = spot.cosOuterCone;
    const double sinOuter = math::Sqrt(1.0 - cosOuter * cosOuter);
    // cos(π/5) ≥ cos(π/4)라 구 반지름 = R/(2cos), 중심 z = 그 값 → nearest 0.1(최소), far =
    // 2·반지름.
    const double sphere = spot.attenuationRadius / (2.0 * cosOuter);
    // 원평면은 감쇠 반경으로 자른다(UE MaxSubjectZ = min(·, Radius) — 구 끝 2·반지름 = R/cos > R).
    CHECK(2.0 * sphere > spot.attenuationRadius);
    CHECK(Near(spotSetup.nearZ, render::ShadowSpotMinNear) &&
          Near(spotSetup.farZ, spot.attenuationRadius));
    CHECK(Near(spotSetup.cotHalfFov, cosOuter / sinOuter));
    CHECK(spotSetup.tileResolution == 504 + 2 * render::ShadowBorder);
    const double spotBias =
        math::Min(3.0 * 512.0 / ((spotSetup.farZ - spotSetup.nearZ) * 504.0) * 2.0 * 0.5, 0.1);
    CHECK(Near(spotSetup.depthBias, spotBias, 1e-5));
    CheckMatrixMatches(spotSetup, Vec3d(-300.0, 40.0, 10.0));
    // 축 위 점의 선형 깊이: near에서 0, far에서 1.
    const auto depthAt = [&](double distance) noexcept {
        return render::ShadowLinearDepth(
            spotSetup, render::ShadowClipOf(spotSetup, spot.position + spotSetup.axisZ * distance));
    };
    CHECK(Near(depthAt(spotSetup.nearZ), 0.0, 1e-9) && Near(depthAt(spotSetup.farZ), 1.0, 1e-9));

    const RenderLightDesc point = LocalLight(render::RenderLightKind::Point);
    const Vec3d axes[] = {{-1.0, 0.0, 0.0}, {1.0, 0.0, 0.0},  {0.0, -1.0, 0.0},
                          {0.0, 1.0, 0.0},  {0.0, 0.0, -1.0}, {0.0, 0.0, 1.0}};
    for (uint32 face = 0; face < render::ShadowPointFaceCount; ++face) {
        const ShadowViewSetup setup =
            render::MakePointFaceShadow(point, 2, face, 248, 1.0f, settings);
        CHECK(setup.kind == ShadowViewKind::PointFace && setup.index == face);
        CHECK(Near(Dot(setup.axisZ, axes[face]), 1.0) && Near(Dot(setup.axisX, setup.axisZ), 0.0) &&
              Near(Dot(setup.axisY, setup.axisZ), 0.0));
        CHECK(Near(setup.nearZ, render::ShadowPointNear) &&
              Near(setup.farZ, point.attenuationRadius));
        CheckMatrixMatches(setup, Vec3d(0.0, 0.0, 0.0));
    }
}

// local 해상도(UE): 화면 반지름 × texel 비율, 배율 > 1이면 상한 앞, 2의 거듭제곱 타일 − 2·border,
// fade 해상도 아래는 fade, 1/256 아래는 그림자 없음.
TEST(ShadowSetup_LocalResolutionAndFade) {
    const ShadowSettings settings;
    const uint32 border = 2 * render::ShadowBorder;
    auto large = render::ComputeLocalShadowResolution(700.0, 1.0f, settings);
    CHECK(large.fadeAlpha == 1.0f && large.innerResolution == 512 - border);
    auto clamped = render::ComputeLocalShadowResolution(5000.0, 1.0f, settings);
    CHECK(clamped.innerResolution == 2048 - border);
    // 배율 2: 상한 앞에 곱해 700 × 2 = 1400 → 타일 1024.
    auto scaled = render::ComputeLocalShadowResolution(700.0, 2.0f, settings);
    CHECK(scaled.innerResolution == 1024 - border);
    // 배율 0.5: 상한 뒤에 곱해 5000 → 2040 × 0.5 = 1020 → 타일 1024.
    // 배율 0.5: 상한 뒤에 곱해 2040 × 0.5 = 1020 → 1020 이하 2의 거듭제곱 512(UE 식).
    auto lowered = render::ComputeLocalShadowResolution(5000.0, 0.5f, settings);
    CHECK(lowered.innerResolution == 512 - border);
    // [2^k − 8, 2^k) 구간: 250 → 128(UE는 desired 이하 2의 거듭제곱 − border).
    auto band = render::ComputeLocalShadowResolution(250.0, 1.0f, settings);
    CHECK(band.innerResolution == 128 - border);
    // fade는 배율을 거친 해상도로 계산한다(UE r.Shadow.DoesFadeUseResolutionScale 1): 100 × 0.5 =
    // 50은 fade 구간이다.
    auto faded = render::ComputeLocalShadowResolution(100.0, 0.5f, settings);
    CHECK(faded.fadeAlpha > 0.0f && faded.fadeAlpha < 1.0f);
    CHECK(render::ComputeLocalShadowResolution(100.0, 1.0f, settings).fadeAlpha == 1.0f);
    // fade 구간(32–64): alpha가 0과 1 사이이고 해상도는 최소 32 위 타일이다.
    auto fading = render::ComputeLocalShadowResolution(48.0, 1.0f, settings);
    CHECK(fading.fadeAlpha > 0.0f && fading.fadeAlpha < 1.0f);
    CHECK(fading.innerResolution + border >= 32);
    auto tiny = render::ComputeLocalShadowResolution(20.0, 1.0f, settings);
    CHECK(tiny.fadeAlpha == 0.0f && tiny.innerResolution == 0);

    // 화면 반지름(UE): point는 반경/거리 × 화면 배율, spot은 원뿔 끝 내접 구.
    const render::RenderView view = PerspectiveView(Vec3d(0.0, 0.0, 0.0), 0.0);
    const RenderLightDesc point = LocalLight(render::RenderLightKind::Point);
    const double scale =
        math::Max(1280.0 * 0.5 * view.invTanHalfFov[0], 720.0 * 0.5 * view.invTanHalfFov[1]);
    CHECK(Near(render::LocalLightScreenRadius(view, point),
               scale * 1500.0 / point.position.Length()));
}

// 직교 화면의 폭이 달라도 그림자의 화면 크기는 같고, 광원이 가까우면 그림자가 사라지지 않는다.
TEST(ShadowSetup_OrthographicViewsKeepLocalShadows) {
    constexpr double Widths[] = {100.0, 2000.0, 100000.0};
    for (const double width : Widths) {
        render::ViewDesc desc;
        desc.id = render::ViewId{SlotHandle{0, 1}};
        desc.projection = render::ViewProjection::Orthographic;
        desc.orthoWidth = width;
        desc.renderSize = IntVec2(1280, 720);
        desc.bufferSize = IntVec2(1280, 720);
        const auto made = render::MakeRenderView(desc);
        REQUIRE(made);
        const render::RenderView& view = made.Value();
        CHECK(render::ShadowScreenScale(view) == 640.0);
        const RenderLightDesc point = LocalLight(render::RenderLightKind::Point);
        const double radius = render::LocalLightScreenRadius(view, point);
        CHECK(Near(radius, 640.0 * 1500.0 / point.position.Length()));
        CHECK(Near(render::TranslucentShadowScreenRadius(view, point.position, 1500.0), radius));
        CHECK(render::ComputeLocalShadowResolution(radius, 1.0f, ShadowSettings{}).fadeAlpha ==
              1.0f);
    }
}

// caster 판정은 보수적이다: 구 안의 표본 점 하나라도 그림자 타일 볼륨 안이면 겹친다고 한다.
TEST(ShadowSetup_CasterOverlapIsConservative) {
    const ShadowSettings settings;
    const render::RenderView view = PerspectiveView(Vec3d(0.0, 0.0, 0.0), 0.0);
    CsmCascade cascades[render::MaxShadowCascades];
    REQUIRE(render::ComputeCsmCascades(view, Sun(), settings, cascades) == 4);
    const ShadowViewSetup setups[] = {
        render::MakeCascadeShadow(Sun(), 0, 0, 1, cascades[1], settings),
        render::MakeSpotShadow(LocalLight(render::RenderLightKind::Spot), 1, 248, 1.0f, settings),
        render::MakePointFaceShadow(LocalLight(render::RenderLightKind::Point), 2, 3, 248, 1.0f,
                                    settings)};
    uint32 seed = 12345;
    const auto next = [&seed]() noexcept {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<double>(seed >> 8) / static_cast<double>(1u << 24);
    };
    uint32 insideCount = 0;
    for (const ShadowViewSetup& setup : setups) {
        const double extent =
            setup.kind == ShadowViewKind::Cascade ? setup.halfWidth * 1.5 : setup.farZ * 1.2;
        for (uint32 sample = 0; sample < 2000; ++sample) {
            const Vec3d center = setup.origin + setup.axisX * ((next() * 2.0 - 1.0) * extent) +
                                 setup.axisY * ((next() * 2.0 - 1.0) * extent) +
                                 setup.axisZ * ((next() * 2.0 - 1.0) * extent);
            const double radius = next() * extent * 0.1;
            bool anyInside = false;
            for (uint32 probe = 0; probe < 16 && !anyInside; ++probe) {
                const Vec3d offset((next() * 2.0 - 1.0), (next() * 2.0 - 1.0),
                                   (next() * 2.0 - 1.0));
                const Vec3d point =
                    center + offset.NormalizedOr(Vec3d(1.0, 0.0, 0.0)) * (radius * next());
                const Vector4<double> clip = render::ShadowClipOf(setup, point);
                if (setup.kind == ShadowViewKind::Cascade) {
                    // 광원 쪽(clip z < 0)은 caster 판정에서 무한하다.
                    anyInside =
                        math::Abs(clip.x) <= 1.0 && math::Abs(clip.y) <= 1.0 && clip.z <= 1.0;
                } else {
                    anyInside = clip.w > 0.0 && math::Abs(clip.x) <= clip.w &&
                                math::Abs(clip.y) <= clip.w && clip.w <= setup.farZ;
                }
            }

            if (anyInside) {
                ++insideCount;
                CHECK(render::ShadowCasterOverlaps(setup, center, radius));
            }
        }
    }

    CHECK(insideCount > 100);
    // cascade는 광원 쪽으로 무한하다: 아주 먼 광원 쪽 caster도 겹친다(받는 쪽 너머는 아니다).
    const ShadowViewSetup& cascade = setups[0];
    CHECK(render::ShadowCasterOverlaps(cascade, cascade.origin - cascade.axisZ * 1.0e6, 10.0));
    CHECK(!render::ShadowCasterOverlaps(
        cascade, cascade.origin + cascade.axisZ * (cascade.depthRange + 100.0), 10.0));
}

// 받는 곳으로 좁힌 판정: 카메라 절두체 안의 점에 그림자를 드리울 수 있는 구는 언제나 남고, 타일
// 안이지만 절두체에 드리우지 못하는 구는 빠진다. 광원이 카메라 축이나 옆면과 나란한 때도 본다.
TEST(ShadowSetup_CascadeReceiverPlanes) {
    const ShadowSettings settings;
    const render::RenderView view = PerspectiveView(Vec3d(1000.0, -2000.0, 300.0), 0.0);
    const Vec3d directions[] = {Vec3d(0.3, 0.2, -1.0), Vec3d(1.0, 0.0, 0.0),
                                Vec3d(-1.0, 0.0, 0.0), Vec3d(0.0, 0.0, -1.0),
                                Vec3d(0.0, 1.0, 0.0),  Vec3d(0.7, -0.7, -0.1)};
    uint32 seed = 777;
    const auto next = [&seed]() noexcept {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<double>(seed >> 8) / static_cast<double>(1u << 24);
    };
    CsmCascade cascades[render::MaxShadowCascades];
    for (const Vec3d& direction : directions) {
        const RenderLightDesc sun = Sun();
        REQUIRE(render::ComputeCsmCascades(view, sun, settings, cascades) == 4);
        for (uint32 index = 0; index < 4; ++index) {
            ShadowViewSetup setup =
                render::MakeCascadeShadow(sun, 0, 0, index, cascades[index], settings);
            // 광원 축을 direction으로 바꾼다.
            const Vec3d axisZ = direction.NormalizedOr(Vec3d(0.0, 0.0, -1.0));
            const Vec3d side =
                math::Abs(axisZ.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
            setup.axisZ = axisZ;
            setup.axisX = Cross(side, axisZ).NormalizedOr(Vec3d(1.0, 0.0, 0.0));
            setup.axisY = Cross(axisZ, setup.axisX);
            setup.origin = setup.cascade.center;
            ShadowViewSetup whole = setup;
            render::SetCascadeReceiverPlanes(setup);
            CHECK(setup.receiverPlaneCount > 0 &&
                  setup.receiverPlaneCount <= render::MaxShadowReceiverPlanes);
            const Vec3d(&corners)[8] = setup.cascade.corners;
            uint32 rejected = 0;
            for (uint32 sample = 0; sample < 1000; ++sample) {
                // 절두체 안의 점: 가까운 면과 먼 면의 같은 자리를 잇는다.
                const double u = next();
                const double v = next();
                const double depth = next();
                Vec3d ends[2];
                for (uint32 end = 0; end < 2; ++end) {
                    const Vec3d top = corners[end * 4] * (1.0 - u) + corners[end * 4 + 2] * u;
                    const Vec3d bottom =
                        corners[end * 4 + 1] * (1.0 - u) + corners[end * 4 + 3] * u;
                    ends[end] = top * (1.0 - v) + bottom * v;
                }

                const Vec3d receiver = ends[0] * (1.0 - depth) + ends[1] * depth;
                const double radius = next() * setup.halfWidth * 0.05;
                // 빛을 거슬러 간 곳에서 radius 안만큼 옆으로 비켜 있어도 그 점을 가릴 수 있다.
                const Vec3d caster = receiver - axisZ * (next() * setup.halfWidth * 3.0) +
                                     setup.axisX * (radius * (next() * 1.4 - 0.7)) +
                                     setup.axisY * (radius * (next() * 1.4 - 0.7));
                CHECK(render::ShadowCasterOverlaps(setup, caster, radius));

                const Vec3d anywhere = setup.origin +
                                       setup.axisX * ((next() * 2.0 - 1.0) * setup.halfWidth) +
                                       setup.axisY * ((next() * 2.0 - 1.0) * setup.halfWidth) -
                                       axisZ * (next() * setup.halfWidth);
                CHECK(render::ShadowCasterOverlaps(whole, anywhere, 1.0));
                rejected += render::ShadowCasterOverlaps(setup, anywhere, 1.0) ? 0u : 1u;
            }

            // 타일의 정사각형은 절두체의 그림자보다 늘 넓다.
            CHECK(rejected > 100);
        }
    }
}

// 카메라가 수평이고 해가 거의 수직이면 절두체의 세로 모서리가 빛과 나란하다. 나란한 모서리로 만든
// 면은 방향이 반올림 오차로 정해진다. 그래도 카메라가 보는 곳은 잘려 나가지 않는다.
TEST(ShadowSetup_CascadeReceiverPlanesParallelEdges) {
    const ShadowSettings settings;
    const RenderLightDesc sun = Sun();
    uint32 seed = 4321;
    const auto next = [&seed]() noexcept {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<double>(seed >> 8) / static_cast<double>(1u << 24) * 2.0 - 1.0;
    };
    CsmCascade cascades[render::MaxShadowCascades];
    for (uint32 sample = 0; sample < 500; ++sample) {
        const Vec3d location(next() * 1.0e6, next() * 1.0e6, next() * 1.0e5);
        const render::RenderView view = PerspectiveView(location, next() * 180.0, 0.0);
        // 회전에서 얻은 수직 방향은 0이어야 할 성분에 이만한 오차가 남는다.
        const Vec3d axisZ(next() * 1.0e-16, next() * 1.0e-16, -1.0);
        REQUIRE(render::ComputeCsmCascades(view, sun, settings, cascades) == 4);
        for (uint32 index = 0; index < 4; ++index) {
            ShadowViewSetup setup =
                render::MakeCascadeShadow(sun, 0, 0, index, cascades[index], settings);
            setup.axisZ = axisZ;
            setup.axisX = Vec3d(1.0, 0.0, 0.0);
            setup.axisY = Cross(axisZ, setup.axisX);
            setup.origin = setup.cascade.center;
            // 카메라가 정확히 수평이면 위아래 꼭짓점의 x와 y가 같아 오차가 생기지 않는다. 행렬을
            // 거친 좌표처럼 1e-9 cm의 오차를 넣는다. 나란한 모서리를 버리지 않으면 여기서 실패한다.
            for (Vec3d& corner : setup.cascade.corners) {
                corner += Vec3d(next(), next(), next()) * 1.0e-9;
            }

            render::SetCascadeReceiverPlanes(setup);
            CHECK(setup.receiverPlaneCount > 0);
            for (const Vec3d& corner : setup.cascade.corners) {
                CHECK(render::ShadowCasterOverlaps(setup, corner, 1.0));
            }
        }
    }
}

// atlas: 겹침 없음·크기 안, 2의 거듭제곱 한 변, 넘치면 뒤(낮은 우선)부터 반씩 강등, 최소 아래면
// 생략, point 면 여섯은 함께.
TEST(ShadowSetup_AtlasPacking) {
    const ShadowSettings settings;
    const RenderLightDesc point = LocalLight(render::RenderLightKind::Point);
    Array<ShadowViewSetup> views(Allocator_());
    for (uint32 index = 0; index < 4; ++index) {
        ShadowViewSetup cascade;
        cascade.kind = ShadowViewKind::Cascade;
        cascade.index = index;
        cascade.tileResolution = 2048;
        cascade.innerResolution = 2048 - 2 * render::ShadowBorder;
        REQUIRE(views.TryPushBack(cascade));
    }

    for (uint32 face = 0; face < render::ShadowPointFaceCount; ++face) {
        REQUIRE(views.TryPushBack(render::MakePointFaceShadow(
            point, 7, face, 1024 - 2 * render::ShadowBorder, 1.0f, settings)));
    }

    auto packed = render::PackShadowAtlas(Allocator_(), views.View(), 8192, 32);
    REQUIRE(packed);
    CHECK(packed.Value().size == 8192 && packed.Value().demoted == 0 &&
          packed.Value().dropped == 0);
    for (usize left = 0; left < views.Size(); ++left) {
        const ShadowViewSetup& a = views[left];
        CHECK(a.placed && a.atlasX + a.tileResolution <= 8192 &&
              a.atlasY + a.tileResolution <= 8192);
        for (usize right = left + 1; right < views.Size(); ++right) {
            const ShadowViewSetup& b = views[right];
            const bool separate = a.atlasX + a.tileResolution <= b.atlasX ||
                                  b.atlasX + b.tileResolution <= a.atlasX ||
                                  a.atlasY + a.tileResolution <= b.atlasY ||
                                  b.atlasY + b.tileResolution <= a.atlasY;
            CHECK(separate);
        }
    }

    // atlas 4096: CSM 넷(2048² × 4)이 이미 가득이라 point 면 여섯을 함께 최소까지 내리고, 그래도 안
    // 되면 그다음 낮은 우선(CSM 마지막 단)을 내린다 — 생략은 모두 최소일 때만이다.
    for (usize index = 4; index < views.Size(); ++index) {
        views[index].tileResolution = 1024;
        views[index].innerResolution = 1024 - 2 * render::ShadowBorder;
    }

    auto small = render::PackShadowAtlas(Allocator_(), views.View(), 4096, 32);
    REQUIRE(small);
    CHECK(small.Value().size == 4096 && small.Value().dropped == 0);
    // 내린 그림자는 point 광원(면 여섯 — 하나로 센다)과 CSM 마지막 단이다.
    CHECK(small.Value().demoted == 2);
    for (usize index = 0; index < 3; ++index) {
        CHECK(views[index].placed && views[index].tileResolution == 2048);
    }

    CHECK(views[3].placed && views[3].tileResolution == 1024);
    for (usize index = 4; index < views.Size(); ++index) {
        CHECK(views[index].placed && views[index].tileResolution == views[4].tileResolution &&
              views[index].tileResolution < 1024);
    }

    // spot 하나의 두 타일(이동 물체, 구운 물체)도 함께 뺀다. 하나로 센다.
    constexpr uint32 FullTile = render::ShadowAtlasMinSize;
    Array<ShadowViewSetup> split(Allocator_());
    for (const uint32 row : {1u, 2u, 2u}) {
        REQUIRE(split.TryPushBack(render::MakeSpotShadow(LocalLight(render::RenderLightKind::Spot),
                                                         row, FullTile - 2 * render::ShadowBorder,
                                                         1.0f, settings)));
    }

    split[2].casters = render::ShadowCasterSet::Baked;
    auto dropped = render::PackShadowAtlas(Allocator_(), split.View(), FullTile, FullTile);
    REQUIRE(dropped);
    CHECK(dropped.Value().dropped == 1 && dropped.Value().demoted == 0);
    CHECK(split[0].placed && !split[1].placed && !split[2].placed);

    // 넉넉하면 최소 크기(1024) atlas다.
    Array<ShadowViewSetup> one(Allocator_());
    REQUIRE(one.TryPushBack(
        render::MakeSpotShadow(LocalLight(render::RenderLightKind::Spot), 0, 120, 1.0f, settings)));
    auto minimal = render::PackShadowAtlas(Allocator_(), one.View(), 8192, 32);
    REQUIRE(minimal);
    CHECK(minimal.Value().size == render::ShadowAtlasMinSize && one[0].placed);
}

// 그림자 view 데이터(26.7절): 행렬 = 타일 clip, uv 사상은 타일 clip (−1, 1)·(1, −1)이 타일 모서리,
// clamp 사각형은 안쪽 영역, 전이 배율은 UE 식, 칸 8 z는 Deferred 수신자 bias 하한, 배치되지 않으면
// 전이 배율 0(가시도 1)이고 cascade 단 분할 칸은 그래도 채운다(빠진 단이 단 선택을 넘기지 않는다).
// point 면 bias는 UE point 식(장치 깊이 단위 — R/ShadowRendering.cpp:1962–1983)이고 수신 쪽 칸
// 7에만 실린다(저장 깊이 bias 칸 8 w는 0 — Renderer 32.7.6절). spot은 정규화 선형 깊이 식 그대로다.
TEST(ShadowSetup_PointFaceBiasAppliesAtReceiver) {
    const ShadowSettings settings;
    RenderLightDesc point = LocalLight(render::RenderLightKind::Point);
    point.shadowBias = 0.5f;
    point.shadowSlopeBias = 0.5f;
    ShadowViewSetup face = render::MakePointFaceShadow(point, 0, 1, 248, 1.0f, settings);
    const double expectedBias = 0.02 * 512.0 / 248.0 * 2.0 * 0.5;
    CHECK(Near(face.depthBias, expectedBias, 1e-6));
    CHECK(Near(face.slopeBias, expectedBias * 3.0 * 0.5, 1e-6));
    face.placed = true;
    shader::ShaderFloat4 data[render::ShadowViewFloat4Count];
    render::PackShadowViewData(face, point, settings, Vec3d(), 2048, data);
    CHECK(data[7].x == 1.0f / 248.0f && data[7].y == face.depthBias &&
          data[7].z == face.slopeBias && data[7].w == 1.0f);
    CHECK(data[8].w == 0.0f);
    // 아주 낮은 해상도에서도 0.1을 넘지 않는다(UE 근평면 잘림 방지).
    const ShadowViewSetup small = render::MakePointFaceShadow(point, 0, 1, 8, 1.0f, settings);
    CHECK(small.depthBias <= 0.1f);
    // spot은 저장 깊이 bias(칸 8 w)를 갖고 칸 7 y·z·w가 0이다.
    const RenderLightDesc spot = LocalLight(render::RenderLightKind::Spot);
    ShadowViewSetup spotSetup = render::MakeSpotShadow(spot, 0, 248, 1.0f, settings);
    spotSetup.placed = true;
    render::PackShadowViewData(spotSetup, spot, settings, Vec3d(), 2048, data);
    CHECK(data[7].y == 0.0f && data[7].z == 0.0f && data[7].w == 0.0f &&
          data[8].w == spotSetup.depthBias);
}

TEST(ShadowSetup_PackShadowViewData) {
    const ShadowSettings settings;
    const RenderLightDesc spot = LocalLight(render::RenderLightKind::Spot);
    ShadowViewSetup setup = render::MakeSpotShadow(spot, 0, 248, 1.0f, settings);
    setup.atlasX = 512;
    setup.atlasY = 256;
    setup.placed = true;
    shader::ShaderFloat4 data[render::ShadowViewFloat4Count];
    const Vec3d camera(-200.0, 30.0, 5.0);
    render::PackShadowViewData(setup, spot, settings, camera, 2048, data);
    const Mat4d matrix = render::TranslatedWorldToShadowClip(setup, camera);
    CHECK(data[1].z == static_cast<float>(matrix.At(1, 2)) &&
          data[3].w == static_cast<float>(matrix.At(3, 3)));
    const auto uvOf = [&](double x, double y) noexcept {
        return Vec3d(x * data[4].x + data[4].y, y * data[4].z + data[4].w, 0.0);
    };
    const Vec3d topLeft = uvOf(-1.0, 1.0);
    const Vec3d bottomRight = uvOf(1.0, -1.0);
    CHECK(Near(topLeft.x, 512.0 / 2048.0, 1e-6) && Near(topLeft.y, 256.0 / 2048.0, 1e-6));
    CHECK(Near(bottomRight.x, (512.0 + 256.0) / 2048.0, 1e-6) &&
          Near(bottomRight.y, (256.0 + 256.0) / 2048.0, 1e-6));
    CHECK(Near(data[5].x, (512.0 + render::ShadowBorder) / 2048.0, 1e-6) &&
          Near(data[5].w, (256.0 + 256.0 - render::ShadowBorder) / 2048.0, 1e-6));
    // local 전이 배율 = 1/((1/60)·2·0.5) = 60.
    CHECK(data[6].x == 0.0f && Near(data[6].w, 60.0, 1e-4));
    // spot 수신자 bias 0.5 → lerp 하한 0.5, atlas 크기와 역수.
    CHECK(data[8].x == 2048.0f && data[8].y == 1.0f / 2048.0f && data[8].z == 0.5f);
    // SSS 투과 그림자(32.3절 RS9a1): 칸 6 z = 1/(far − near), 칸 8 w = 깊이 bias.
    CHECK(Near(data[6].z, 1.0 / (setup.farZ - setup.nearZ), 1e-9) && data[8].w == setup.depthBias);
    // local 칸 7 x = 1 / 안쪽 해상도(32.7절 — point 투과 표본 반경), 나머지 0.
    CHECK(data[7].x == 1.0f / 248.0f && data[7].y == 0.0f && data[7].w == 0.0f);
    setup.placed = false;
    render::PackShadowViewData(setup, spot, settings, camera, 2048, data);
    CHECK(data[6].w == 0.0f && data[0].x == 0.0f && data[7].y == 0.0f);

    // 배치되지 않은 cascade도 단 분할(칸 7)이 있다.
    const render::RenderView view = PerspectiveView(Vec3d(0.0, 0.0, 0.0), 0.0);
    const RenderLightDesc sun = Sun();
    CsmCascade cascades[render::MaxShadowCascades];
    REQUIRE(render::ComputeCsmCascades(view, sun, settings, cascades) == 4);
    ShadowViewSetup cascade = render::MakeCascadeShadow(sun, 0, 0, 1, cascades[1], settings);
    cascade.placed = false;
    render::PackShadowViewData(cascade, sun, settings, camera, 2048, data);
    CHECK(data[6].w == 0.0f && data[0].x == 0.0f);
    CHECK(data[7].x == static_cast<float>(cascades[1].splitNear) &&
          data[7].y == static_cast<float>(cascades[1].splitFar) &&
          data[7].z == static_cast<float>(cascades[1].fadePlane) &&
          data[7].w == static_cast<float>(cascades[1].fadeLength));
    // 배치된 cascade의 칸 6 z = 1/(2·depthRange)(정규화 깊이 범위), 칸 8 w = 깊이 bias다.
    cascade.placed = true;
    render::PackShadowViewData(cascade, sun, settings, camera, 2048, data);
    CHECK(data[6].x == 1.0f);
    CHECK(Near(data[6].z * (2.0 * cascade.depthRange), 1.0, 1e-6));
    CHECK(data[8].w == cascade.depthBias);
    CHECK(cascade.depthBias > 0.0f);
}

// Deferred 수신자 bias 하한(UE GetShaderReceiverDepthBias — 26.7절): 1 − clamp(bias, 0, 1).
// directional CSMReceiverBias 0.9, spot SpotLightReceiverBias 0.5, point 면은 그 view의 slope bias.
TEST(ShadowSetup_ReceiverDepthBias) {
    ShadowSettings settings;
    ShadowViewSetup setup;
    setup.kind = ShadowViewKind::Cascade;
    CHECK(Near(render::ShadowReceiverDepthBias(setup, settings), 0.1, 1e-6));
    setup.kind = ShadowViewKind::Spot;
    CHECK(render::ShadowReceiverDepthBias(setup, settings) == 0.5f);
    setup.kind = ShadowViewKind::PointFace;
    setup.slopeBias = 0.25f;
    CHECK(render::ShadowReceiverDepthBias(setup, settings) == 0.75f);
    setup.slopeBias = 3.0f;
    CHECK(render::ShadowReceiverDepthBias(setup, settings) == 0.0f);
    settings.csmReceiverBias = -1.0f;
    setup.kind = ShadowViewKind::Cascade;
    CHECK(render::ShadowReceiverDepthBias(setup, settings) == 1.0f);
}

// 그림자 캐시 방식 판정(43.5c절 BW3a·43.5d절 BW3b — UE ComputeWholeSceneShadowCacheModes·
// ComputeViewDependentWholeSceneShadowCacheModes)이다.
TEST(ShadowSetup_ShadowCacheModeTable) {
    render::ShadowCacheQuery valid;
    valid.enabled = true;
    valid.entryExists = true;
    valid.projectionCompatible = true;
    valid.projectionSame = true;
    valid.castersSame = true;
    valid.textureReady = true;
    valid.entryComplete = true;
    valid.withinBudget = true;
    CHECK(render::ChooseShadowCacheMode(valid) == render::ShadowCacheMode::Reuse);
    // 예산은 Reuse에 상관없다(이미 있는 항목).
    render::ShadowCacheQuery query = valid;
    query.withinBudget = false;
    CHECK(render::ChooseShadowCacheMode(query) == render::ShadowCacheMode::Reuse);
    // 끔은 늘 Uncached다. 항목이 있는데 투영이 호환이 아니면(CSM 광원 방향 변경) 예산과 상관없이
    // Uncached다. 항목이 없으면 호환 여부를 보지 않는다.
    query = valid;
    query.enabled = false;
    CHECK(render::ChooseShadowCacheMode(query) == render::ShadowCacheMode::Uncached);
    query = valid;
    query.projectionCompatible = false;
    CHECK(render::ChooseShadowCacheMode(query) == render::ShadowCacheMode::Uncached);
    query.entryExists = false;
    CHECK(render::ChooseShadowCacheMode(query) == render::ShadowCacheMode::Refresh);
    // 항목 없음·서명 다름·텍스처 미준비·불완전 항목(45.2.10절 TNR1b3b2)은 예산 안이면 Refresh,
    // 넘으면 Uncached다.
    bool render::ShadowCacheQuery::* const breaks[] = {
        &render::ShadowCacheQuery::entryExists, &render::ShadowCacheQuery::projectionSame,
        &render::ShadowCacheQuery::castersSame, &render::ShadowCacheQuery::textureReady,
        &render::ShadowCacheQuery::entryComplete};
    for (bool render::ShadowCacheQuery::* const field : breaks) {
        query = valid;
        query.*field = false;
        CHECK(render::ChooseShadowCacheMode(query) == render::ShadowCacheMode::Refresh);
        query.withinBudget = false;
        CHECK(render::ChooseShadowCacheMode(query) == render::ShadowCacheMode::Uncached);
    }
}

// 캐시 투영 서명은 저장 깊이를 정하는 값 모두를 본다(43.5c절 BW3a).
TEST(ShadowSetup_ShadowCacheProjection) {
    render::ShadowViewSetup a;
    a.kind = ShadowViewKind::Spot;
    a.lightRow = 3;
    a.origin = Vec3d(100.0, 0.0, 50.0);
    a.cotHalfFov = 1.5;
    a.nearZ = 1.0;
    a.farZ = 400.0;
    a.innerResolution = 512;
    a.tileResolution = 520;
    a.depthBias = 0.001f;
    CHECK(render::SameShadowCacheProjection(a, a));
    render::ShadowViewSetup b = a;
    // atlas 자리는 서명이 아니다(타일만 옮겨도 캐시를 쓴다).
    b.atlasX = 1024;
    b.placed = true;
    CHECK(render::SameShadowCacheProjection(a, b));
    b = a;
    b.origin.x += 1.0;
    CHECK(!render::SameShadowCacheProjection(a, b));
    b = a;
    b.tileResolution = 264;
    CHECK(!render::SameShadowCacheProjection(a, b));
    b = a;
    b.depthBias = 0.002f;
    CHECK(!render::SameShadowCacheProjection(a, b));
    b = a;
    b.index = 1;
    CHECK(!render::SameShadowCacheProjection(a, b));
    b = a;
    b.viewIndex = 1;
    CHECK(!render::SameShadowCacheProjection(a, b));
    // 같은 투영의 움직이는 물체 타일과 구운 물체 타일은 항목이 다르다(30.6.6절).
    b = a;
    b.casters = render::ShadowCasterSet::Baked;
    CHECK(!render::SameShadowCacheKey(a, b));
    CHECK(!render::SameShadowCacheProjection(a, b));
    // local은 투영이 달라도 호환이다(같은 프레임 Refresh).
    b = a;
    b.axisZ = Vec3d(0.0, 1.0, 0.0);
    CHECK(render::ShadowCacheProjectionCompatible(a, b));
}

// CSM 단(43.5d절 BW3b): 카메라 이동(origin·깊이 범위)은 호환이지만 같지 않고, 광원 방향(축)·단
// 반경(반폭)·view 변경은 비호환이다.
TEST(ShadowSetup_CsmCacheProjection) {
    render::ShadowViewSetup a;
    a.kind = ShadowViewKind::Cascade;
    a.lightRow = 0;
    a.viewIndex = 0;
    a.index = 2;
    a.origin = Vec3d(500.0, 0.0, 0.0);
    a.halfWidth = 800.0;
    a.depthRange = 5000.0;
    a.innerResolution = 1016;
    a.tileResolution = 1024;
    CHECK(render::SameShadowCacheProjection(a, a));
    CHECK(render::ShadowCacheProjectionCompatible(a, a));
    render::ShadowViewSetup b = a;
    b.origin.x += 8.0;
    CHECK(!render::SameShadowCacheProjection(a, b));
    CHECK(render::ShadowCacheProjectionCompatible(a, b));
    b = a;
    b.depthRange = 6000.0;
    CHECK(!render::SameShadowCacheProjection(a, b));
    CHECK(render::ShadowCacheProjectionCompatible(a, b));
    b = a;
    b.halfWidth = 900.0;
    CHECK(!render::ShadowCacheProjectionCompatible(a, b));
    b = a;
    b.axisZ = Vec3d(0.0, 1.0, 0.0);
    CHECK(!render::ShadowCacheProjectionCompatible(a, b));
    b = a;
    b.viewIndex = 1;
    CHECK(!render::ShadowCacheProjectionCompatible(a, b));
}

// 물체가 받는 정적 그림자는 물체 구가 CSM이 사라지기 시작하는 거리 − 200보다 멀리 닿을 때만
// 만든다(UE ShadowSetup.cpp:3605–3612).
TEST(ShadowSetup_NeedsPreshadow) {
    constexpr double Radius = 50.0;
    const render::RenderView view = PerspectiveView(Vec3d(100.0, 0.0, 0.0), 0.0);
    render::ShadowDistanceFade fade;
    // 1000에서 사라지기 시작한다.
    fade.scale = 0.01;
    fade.offset = -10.0;
    const auto needs = [&](double distance) noexcept {
        return render::NeedsPreshadow(view, fade, Vec3d(100.0 + distance, 0.0, 0.0), Radius);
    };
    CHECK(!needs(700.0));
    CHECK(!needs(749.0));
    CHECK(needs(751.0));
    CHECK(needs(5000.0));
    // CSM이 없으면 언제나 만든다.
    fade.scale = 0.0;
    fade.offset = 1.0;
    CHECK(needs(0.0));
}

} // namespace shadow_setup_tests_file
