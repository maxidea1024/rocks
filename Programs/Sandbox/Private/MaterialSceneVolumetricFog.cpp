#include "MaterialSceneVolumetricFog.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector4.h>
#include <Renderer/HeightFog.h>
#include <stdio.h>
#include <string.h>

// 장면 Y(볼륨 안개 — Docs/Design/Renderer 40.5b절 VF2) 값·CPU 참조다.
namespace sandbox {

namespace {

// 균일 안개 밀도(1/cm — 표시 값 0.2 ÷ 1000)와 볼륨 원평면(cm), 해석 안개 inscattering 색이다.
constexpr float SceneYFogDensity = 2.0e-4f;
constexpr float SceneYFogDistance = 3000.0f;
const rocks::Vec3d SceneYInscattering(0.02, 0.03, 0.04);
// 광원 색·방향(광원 쪽)·CSM 거리(cm)다.
constexpr double SceneYLightLevel = 5.0;
const rocks::Vec3d SceneYToLight(0.0, 0.0, 1.0);
constexpr double SceneYShadowDistance = 5000.0;
// view 전방이다(카메라 회전 없음 — +X).
const rocks::Vec3d SceneYViewForward(1.0, 0.0, 0.0);
// 하늘 표본 픽셀이다: 그림자 밖(오른쪽 — 열 y = 0.53·(x − 100)이라 상자 그림자 |y| ≤ 100을 비켜
// 간다)과 그림자 속(가운데 — x 600–2400 구간이 상자 그림자 아래)이다. 두 열 모두 상자 아래를
// 지난다.
constexpr rocks::int32 SceneYSkyClearX = 196;
constexpr rocks::int32 SceneYSkyShadowX = 127;
constexpr rocks::int32 SceneYSkyRow = 124;
// 대조 허용 오차(상대·절대 — RGBA16Float, froxel 사이 xy 보간)다.
constexpr double SceneYRelativeTolerance = 0.05;
constexpr double SceneYAbsoluteTolerance = 2.0e-3;
// 그림자 속 열 / 그림자 없는 참조 비 범위다(예상 약 0.5 — 그림자 구간이 열의 60%).
constexpr double SceneYShadowRatioMin = 0.15;
constexpr double SceneYShadowRatioMax = 0.75;
// reversed-Z 근평면 장치 깊이다.
constexpr double SceneYNearDeviceDepth = 1.0;
// 필터 run이 삼선형 run과 "다르다"고 볼 채널 차(RGBA16Float 반올림보다 크다)다.
constexpr double SceneYFilteredDifference = 1.0e-4;
// sky run(40.5b절 VF2r)의 sky light 값과, sky가 켬 run보다 밝다고 볼 빨강 채널 차(절대 허용 오차의
// 두 배)다.
const rocks::Vec3d SceneYSkyLightColor(0.8, 1.0, 1.2);
constexpr float SceneYSkyVolumetricIntensity = 1.5f;
const rocks::Vec3d SceneYSkyLowerHemisphere(0.5, 0.5, 0.5);
constexpr double SceneYSkyMinContribution = 4.0e-3;
// UE SHAmbientFunction 1/(2√π)(덮어쓰기 sky)와 셰이더 Luminance의 Rec.709 가중치(UE
// LuminanceFactors — sRGB 작업 색 공간)다.
constexpr double SceneYShAmbient = 0.28209479177387814;
const rocks::Vec3d SceneYLuminanceWeights(0.2126390059, 0.7151686788, 0.0721923154);

double SceneYHalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::Vec3d SceneYPixelColor(const VolumetricFogSceneReadback& run, rocks::uint32 path,
                              rocks::int32 x, rocks::int32 y) noexcept {
    const rocks::usize pixel = static_cast<rocks::usize>(y) * run.size.x + x;
    return rocks::Vec3d(SceneYHalfAt(run.colors[path], pixel * 4),
                        SceneYHalfAt(run.colors[path], pixel * 4 + 1),
                        SceneYHalfAt(run.colors[path], pixel * 4 + 2));
}

// 픽셀 중심 광선 방향(단위 — 근평면 점의 translated 위치)이다.
rocks::Vec3d SceneYPixelRay(const rocks::render::RenderView& view, rocks::int32 x,
                            rocks::int32 y) noexcept {
    const double ndcX = (x + 0.5 - view.viewRectMin.x) / view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - (y + 0.5 - view.viewRectMin.y) / view.renderSize.y * 2.0;
    const rocks::Vec4d nearPoint = view.clipToTranslatedWorld.TransformVector4(
        rocks::Vec4d(ndcX, ndcY, SceneYNearDeviceDepth, 1.0));
    return rocks::Vec3d(nearPoint.x / nearPoint.w, nearPoint.y / nearPoint.w,
                        nearPoint.z / nearPoint.w)
        .TryNormalize()
        .Value();
}

// world 점의 픽셀이다(viewport — y 아래).
rocks::IntVec2 SceneYPixelOf(const rocks::render::RenderView& view,
                             const rocks::Vec3d& world) noexcept {
    const rocks::Vec3d relative = world - view.cameraLocation;
    const rocks::Vec4d clip = view.translatedWorldToClip.TransformVector4(
        rocks::Vec4d(relative.x, relative.y, relative.z, 1.0));
    const double x = (clip.x / clip.w * 0.5 + 0.5) * view.renderSize.x + view.viewRectMin.x;
    const double y = (clip.y / clip.w * -0.5 + 0.5) * view.renderSize.y + view.viewRectMin.y;
    return rocks::IntVec2(static_cast<rocks::int32>(rocks::math::Floor(x)),
                          static_cast<rocks::int32>(rocks::math::Floor(y)));
}

// 덮어쓰기 run의 주 directional 색이다: 안개 방향성 inscattering 색(상수 — 안개 색 × 해 휘도) ×
// Luminance(광원 색)(셰이더 VolumetricFog.rsf — UE VolumetricFog.usf:982–986).
rocks::Vec3d SceneYOverrideLightColor(const VolumetricFogSceneReadback& run,
                                      rocks::uint32 path) noexcept {
    const auto& color = run.fogConstants[path].directionalInscatteringColor;
    return rocks::Vec3d(color.x, color.y, color.z) *
           rocks::Dot(VolumetricFogSceneLight().color, SceneYLuminanceWeights);
}

// 열 방향 ray의 sky 산란광(CPU 열 skyLighting)이다: sky run이 아니면 0, 덮어쓰기면 안개 색 ÷ 2√π ×
// 배율(하늘 ambient 0 — CheckVolumetricFogSky가 단언), 아니면 sky 색 × SH 확산(−g·ray) × 배율이다.
rocks::Vec3d SceneYSkyLighting(const VolumetricFogSceneReadback& run, rocks::uint32 path,
                               const rocks::Vec3d& ray) noexcept {
    if (!run.sky) {
        return rocks::Vec3d();
    }

    if (run.overrideColors) {
        const auto& fogColor = run.fogConstants[path].exponentialFogColorParameter;
        return rocks::Vec3d(fogColor.x, fogColor.y, fogColor.z) *
               (SceneYShAmbient * run.skyIntensity);
    }

    const double g = VolumetricFogSceneFog(true).volumetricFogScatteringDistribution;
    const rocks::Vec3d diffuse = rocks::render::SkyShDiffuse(run.skyIrradiance, ray * -g);
    return rocks::Vec3d(run.skyColor.x * diffuse.x, run.skyColor.y * diffuse.y,
                        run.skyColor.z * diffuse.z) *
           run.skyIntensity;
}

// 카메라 → 수신점(방향 ray, view 깊이 viewDepth)의 안개 (rgb, a)다: 해석 안개(볼륨이 켜졌으면 볼륨
// 원평면 / cos 앞을 뺀다 — 셰이더 VolumetricFogExcludeDistance) 위에 볼륨 열(그림자 없음)을 얹는다
// (CombineVolumetricFog).
rocks::Vec4d SceneYFogAt(const VolumetricFogSceneReadback& run, rocks::uint32 path,
                         const rocks::Vec3d& ray, double viewDepth) noexcept {
    const rocks::render::VolumetricFogView& volume = run.volumes[path];
    const double cosine = rocks::Dot(ray, SceneYViewForward);
    rocks::render::HeightFogConstants constants = run.fogConstants[path];
    if (volume.enabled) {
        constants.exponentialFogParameters.w = static_cast<float>(rocks::math::Max(
            static_cast<double>(constants.exponentialFogParameters.w), volume.farPlane / cosine));
    }

    const rocks::render::HeightFogSample analytic =
        rocks::render::EvaluateHeightFog(constants, ray * (viewDepth / cosine), rocks::Vec3d());
    if (!volume.enabled) {
        return rocks::Vec4d(analytic.color.x, analytic.color.y, analytic.color.z,
                            analytic.transmittance);
    }

    rocks::render::VolumetricFogColumnInputs inputs;
    inputs.cameraLocation = run.views[path].cameraLocation;
    inputs.rayDirection = ray;
    inputs.cosToForward = cosine;
    inputs.lightColor = run.overrideColors
                            ? SceneYOverrideLightColor(run, path)
                            : rocks::Vec3d(SceneYLightLevel, SceneYLightLevel, SceneYLightLevel) *
                                  (run.lightFunctionScale * run.cloudShadowScale);
    inputs.toLight = SceneYToLight;
    inputs.skyLighting = SceneYSkyLighting(run, path, ray);
    const rocks::Vec4d column = rocks::render::EvaluateVolumetricFogColumnAtDepth(
        VolumetricFogSceneFog(true), volume, inputs, viewDepth);
    return rocks::Vec4d(column.x + analytic.color.x * column.w,
                        column.y + analytic.color.y * column.w,
                        column.z + analytic.color.z * column.w, column.w * analytic.transmittance);
}

// 하늘 픽셀 참조(장면 색 0 위 안개 — 수신점은 셰이더처럼 방향 × 하늘 거리)다.
rocks::Vec3d SceneYSkyExpected(const VolumetricFogSceneReadback& run, rocks::uint32 path,
                               const rocks::Vec3d& ray) noexcept {
    const double skyDistance = run.fogConstants[path].fogDistances.y;
    const rocks::Vec4d fog =
        SceneYFogAt(run, path, ray, skyDistance * rocks::Dot(ray, SceneYViewForward));
    return rocks::Vec3d(fog.x, fog.y, fog.z);
}

bool SceneYNear(const rocks::Vec3d& actual, const rocks::Vec3d& expected) noexcept {
    const double a[3] = {actual.x, actual.y, actual.z};
    const double e[3] = {expected.x, expected.y, expected.z};
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        if (rocks::math::Abs(a[channel] - e[channel]) >
            SceneYAbsoluteTolerance + SceneYRelativeTolerance * rocks::math::Abs(e[channel])) {
            return false;
        }
    }

    return true;
}

void SceneYReport(const char* label, const char* path, const rocks::Vec3d& actual,
                  const rocks::Vec3d& expected) noexcept {
    printf("    scene Y %s %s: (%.5f, %.5f, %.5f) expected (%.5f, %.5f, %.5f)\n", label, path,
           actual.x, actual.y, actual.z, expected.x, expected.y, expected.z);
}

// 투명 판 픽셀 참조다: opacity × (C·F.a + F.rgb) + (1 − opacity) × 뒤 하늘(SrcAlpha·InvSrcAlpha).
rocks::Vec3d SceneYPlateExpected(const VolumetricFogSceneReadback& run, rocks::uint32 path,
                                 const rocks::Vec3d& ray) noexcept {
    const double viewDepth = VolumetricFogScenePlateCenter.x - run.views[path].cameraLocation.x;
    const rocks::Vec4d fog = SceneYFogAt(run, path, ray, viewDepth);
    const rocks::Vec3d sky = SceneYSkyExpected(run, path, ray);
    const rocks::Vec3d front(run.plateEmissive.x * fog.w + fog.x,
                             run.plateEmissive.y * fog.w + fog.y,
                             run.plateEmissive.z * fog.w + fog.z);
    return front * run.plateOpacity + sky * (1.0 - run.plateOpacity);
}

// 보수 깊이 끔 대조 허용 오차(절대·상대 — RGBA16Float)다.
constexpr double SceneYConservativeAbsolute = 1.0e-3;
constexpr double SceneYConservativeRelative = 0.01;

bool SceneYSameBytes(const rocks::Array<rocks::uint8>& left,
                     const rocks::Array<rocks::uint8>& right) noexcept {
    return !left.IsEmpty() && left.Size() == right.Size() &&
           memcmp(left.Data(), right.Data(), left.Size()) == 0;
}

} // namespace

rocks::render::RenderHeightFogDesc VolumetricFogSceneFog(bool volumetric) noexcept {
    rocks::render::RenderHeightFogDesc fog;
    fog.present = true;
    fog.density[0] = SceneYFogDensity;
    fog.heightFalloff[0] = 0.0f;
    fog.inscatteringColor = SceneYInscattering;
    fog.volumetricFog = volumetric;
    fog.volumetricFogDistance = SceneYFogDistance;
    return fog;
}

rocks::render::RenderSkyLightDesc VolumetricFogSceneSkyLight() noexcept {
    rocks::render::RenderSkyLightDesc sky;
    sky.present = true;
    sky.color = SceneYSkyLightColor;
    sky.lowerHemisphereIsBlack = true;
    sky.lowerHemisphereColor = SceneYSkyLowerHemisphere;
    sky.lowerHemisphereCoverage = 1.0;
    sky.capturePosition = rocks::Vec3d();
    sky.realTimeCapture = false;
    sky.volumetricScatteringIntensity = SceneYSkyVolumetricIntensity;
    return sky;
}

rocks::render::RenderLightDesc VolumetricFogSceneLight() noexcept {
    rocks::render::RenderLightDesc light;
    light.kind = rocks::render::RenderLightKind::Directional;
    light.direction = SceneYToLight;
    light.tangent = rocks::Vec3d(1.0, 0.0, 0.0);
    light.color = rocks::Vec3d(SceneYLightLevel, SceneYLightLevel, SceneYLightLevel);
    light.castShadows = true;
    light.castVolumetricShadow = true;
    light.volumetricScatteringIntensity = 1.0f;
    light.dynamicShadowDistance = SceneYShadowDistance;
    return light;
}

void CheckVolumetricFogScene(const VolumetricFogSceneReadback& on,
                             const VolumetricFogSceneReadback& off,
                             VolumetricFogSceneCheck check) noexcept {
    check(on.present && off.present, "scene Y runs read back");
    if (!on.present || !off.present) {
        return;
    }

    const char* const pathNames[VolumetricFogSceneViewCount] = {"forward", "deferred"};
    for (rocks::uint32 path = 0; path < VolumetricFogSceneViewCount; ++path) {
        const char* const name = pathNames[path];
        check(on.volumes[path].enabled && !off.volumes[path].enabled,
              "scene Y builds the grid only when volumetric fog is on");
        if (!on.volumes[path].enabled) {
            continue;
        }

        const rocks::Vec3d clearRay = SceneYPixelRay(on.views[path], SceneYSkyClearX, SceneYSkyRow);
        const rocks::Vec3d shadowRay =
            SceneYPixelRay(on.views[path], SceneYSkyShadowX, SceneYSkyRow);
        // (1) 그림자 밖 하늘.
        const rocks::Vec3d clear = SceneYPixelColor(on, path, SceneYSkyClearX, SceneYSkyRow);
        const rocks::Vec3d clearExpected = SceneYSkyExpected(on, path, clearRay);
        if (!SceneYNear(clear, clearExpected)) {
            SceneYReport("clear sky", name, clear, clearExpected);
        }

        check(SceneYNear(clear, clearExpected),
              "scene Y unshadowed sky matches the CPU volumetric column");
        // (2) 그림자 속 열.
        const rocks::Vec3d shadowed = SceneYPixelColor(on, path, SceneYSkyShadowX, SceneYSkyRow);
        const rocks::Vec3d unshadowed = SceneYSkyExpected(on, path, shadowRay);
        const double ratio = shadowed.x / rocks::math::Max(unshadowed.x, 1.0e-6);
        if (!(ratio >= SceneYShadowRatioMin && ratio <= SceneYShadowRatioMax)) {
            SceneYReport("shadowed sky", name, shadowed, unshadowed);
        }

        check(ratio >= SceneYShadowRatioMin && ratio <= SceneYShadowRatioMax,
              "scene Y sky under the box shadow is darker than the unshadowed column");
        // (3) 끈 run.
        const rocks::Vec3d offClear = SceneYPixelColor(off, path, SceneYSkyClearX, SceneYSkyRow);
        const rocks::Vec3d offShadow = SceneYPixelColor(off, path, SceneYSkyShadowX, SceneYSkyRow);
        const rocks::Vec3d offClearExpected = SceneYSkyExpected(off, path, clearRay);
        const rocks::Vec3d offShadowExpected = SceneYSkyExpected(off, path, shadowRay);
        if (!SceneYNear(offClear, offClearExpected) || !SceneYNear(offShadow, offShadowExpected)) {
            SceneYReport("off sky", name, offClear, offClearExpected);
            SceneYReport("off shadow sky", name, offShadow, offShadowExpected);
        }

        check(SceneYNear(offClear, offClearExpected) && SceneYNear(offShadow, offShadowExpected),
              "scene Y without volumetric fog keeps the analytic height fog");
        // (4) 투명 판.
        const rocks::IntVec2 plate = SceneYPixelOf(on.views[path], VolumetricFogScenePlateCenter);
        const rocks::Vec3d plateRay = SceneYPixelRay(on.views[path], plate.x, plate.y);
        const rocks::Vec3d plateOn = SceneYPixelColor(on, path, plate.x, plate.y);
        const rocks::Vec3d plateOff = SceneYPixelColor(off, path, plate.x, plate.y);
        const rocks::Vec3d plateOnExpected = SceneYPlateExpected(on, path, plateRay);
        const rocks::Vec3d plateOffExpected = SceneYPlateExpected(off, path, plateRay);
        if (!SceneYNear(plateOn, plateOnExpected) || !SceneYNear(plateOff, plateOffExpected)) {
            SceneYReport("plate on", name, plateOn, plateOnExpected);
            SceneYReport("plate off", name, plateOff, plateOffExpected);
        }

        check(SceneYNear(plateOn, plateOnExpected),
              "scene Y translucent plate receives the volumetric fog at its depth");
        check(SceneYNear(plateOff, plateOffExpected),
              "scene Y translucent plate keeps the analytic fog without volumetric fog");
        printf("    scene Y %s: grid %dx%dx%d, clear sky %.4f (CPU %.4f), shadow ratio %.3f, "
               "off sky %.4f (CPU %.4f), plate blue on %.4f (CPU %.4f) off %.4f (CPU %.4f)\n",
               name, on.volumes[path].grid.x, on.volumes[path].grid.y, on.volumes[path].grid.z,
               clear.x, clearExpected.x, ratio, offClear.x, offClearExpected.x, plateOn.z,
               plateOnExpected.z, plateOff.z, plateOffExpected.z);
    }
}

void CheckVolumetricFogFiltering(const VolumetricFogSceneReadback& on,
                                 const VolumetricFogSceneReadback& bicubic,
                                 const VolumetricFogSceneReadback& tricubic,
                                 VolumetricFogSceneCheck check) noexcept {
    check(on.present && bicubic.present && tricubic.present,
          "scene Y filtering quality runs read back");
    if (!on.present || !bicubic.present || !tricubic.present) {
        return;
    }

    const char* const pathNames[VolumetricFogSceneViewCount] = {"forward", "deferred"};
    const VolumetricFogSceneReadback* const runs[2] = {&bicubic, &tricubic};
    const char* const runNames[2] = {"bicubic", "tricubic"};
    for (rocks::uint32 index = 0; index < 2; ++index) {
        const VolumetricFogSceneReadback& run = *runs[index];
        for (rocks::uint32 path = 0; path < VolumetricFogSceneViewCount; ++path) {
            if (!run.volumes[path].enabled || run.colors[path].Size() != on.colors[path].Size()) {
                check(false, "scene Y filtering quality run has the volume and the same frame");
                continue;
            }

            // 매끄러운 영역(그림자 밖 하늘·투명 판)은 CPU 열 참조와 같다.
            const rocks::Vec3d clearRay =
                SceneYPixelRay(run.views[path], SceneYSkyClearX, SceneYSkyRow);
            const rocks::Vec3d clear = SceneYPixelColor(run, path, SceneYSkyClearX, SceneYSkyRow);
            const rocks::Vec3d clearExpected = SceneYSkyExpected(run, path, clearRay);
            const rocks::IntVec2 plate =
                SceneYPixelOf(run.views[path], VolumetricFogScenePlateCenter);
            const rocks::Vec3d plateRay = SceneYPixelRay(run.views[path], plate.x, plate.y);
            const rocks::Vec3d plateColor = SceneYPixelColor(run, path, plate.x, plate.y);
            const rocks::Vec3d plateExpected = SceneYPlateExpected(run, path, plateRay);
            if (!SceneYNear(clear, clearExpected) || !SceneYNear(plateColor, plateExpected)) {
                SceneYReport(runNames[index], pathNames[path], clear, clearExpected);
                SceneYReport(runNames[index], pathNames[path], plateColor, plateExpected);
            }

            check(SceneYNear(clear, clearExpected) && SceneYNear(plateColor, plateExpected),
                  "scene Y filtered volumetric fog keeps smooth regions at the CPU column");
            // 필터가 실제로 돈다: 같은 프레임의 삼선형 run과 다른 픽셀이 있다(그림자 경계).
            rocks::uint32 changed = 0;
            const rocks::usize pixels = static_cast<rocks::usize>(run.size.x) * run.size.y;
            for (rocks::usize pixel = 0; pixel < pixels; ++pixel) {
                bool differs = false;
                for (rocks::usize channel = 0; channel < 3; ++channel) {
                    differs = differs ||
                              rocks::math::Abs(SceneYHalfAt(run.colors[path], pixel * 4 + channel) -
                                               SceneYHalfAt(on.colors[path], pixel * 4 + channel)) >
                                  SceneYFilteredDifference;
                }

                changed += differs ? 1u : 0u;
            }

            printf("    scene Y %s %s: clear sky %.4f (CPU %.4f), plate blue %.4f (CPU %.4f), "
                   "pixels changed from trilinear %u\n",
                   runNames[index], pathNames[path], clear.x, clearExpected.x, plateColor.z,
                   plateExpected.z, changed);
            check(changed > 0, "scene Y filtering quality changes pixels from the trilinear run");
        }
    }
}

void CheckVolumetricFogTemporal(const VolumetricFogSceneReadback& on,
                                const VolumetricFogSceneReadback& cut,
                                const VolumetricFogSceneReadback& noConservative,
                                VolumetricFogSceneCheck check) noexcept {
    check(on.present && cut.present && noConservative.present, "scene Y temporal runs read back");
    if (!on.present || !cut.present || !noConservative.present) {
        return;
    }

    const rocks::uint32 views = VolumetricFogSceneViewCount;
    check(on.frames == 2 && on.historyViews[0] == 0 && on.historyViews[1] == views,
          "scene Y uses the volumetric fog history from the second frame");
    check(cut.frames == VolumetricFogSceneMaxFrames && cut.historyViews[0] == 0 &&
              cut.historyViews[1] == views && cut.historyViews[2] == views &&
              cut.historyViews[3] == 0,
          "scene Y drops the volumetric fog history on a camera cut");
    double worst = 0.0;
    double worstHistory = 0.0;
    bool conservativeSame = true;
    for (rocks::uint32 path = 0; path < views; ++path) {
        check(SceneYSameBytes(cut.colors[path], on.firstColors[path]),
              "scene Y cut frame equals a fresh first frame byte for byte");
        // history 없는 첫 프레임은 컬링만 다르다(단언), 둘째 프레임 차는 출력만 한다.
        const rocks::Array<rocks::uint8>* pairs[2][2] = {
            {&on.firstColors[path], &noConservative.firstColors[path]},
            {&on.colors[path], &noConservative.colors[path]}};
        for (rocks::uint32 pair = 0; pair < 2; ++pair) {
            const rocks::Array<rocks::uint8>& a = *pairs[pair][0];
            const rocks::Array<rocks::uint8>& b = *pairs[pair][1];
            if (a.Size() != b.Size() || a.IsEmpty()) {
                conservativeSame = false;
                continue;
            }

            for (rocks::usize index = 0; index * 2 < a.Size(); ++index) {
                if (index % 4 == 3) {
                    continue;
                }

                const double x = SceneYHalfAt(a, index);
                const double difference = rocks::math::Abs(x - SceneYHalfAt(b, index));
                if (pair == 1) {
                    worstHistory = rocks::math::Max(worstHistory, difference);
                    continue;
                }

                worst = rocks::math::Max(worst, difference);
                if (difference >
                    SceneYConservativeAbsolute + SceneYConservativeRelative * rocks::math::Abs(x)) {
                    conservativeSame = false;
                }
            }
        }
    }

    printf("    scene Y temporal: history views %u/%u, cut history %u/%u/%u/%u, conservative depth "
           "off max difference first frame %.5f, with history %.5f\n",
           on.historyViews[0], on.historyViews[1], cut.historyViews[0], cut.historyViews[1],
           cut.historyViews[2], cut.historyViews[3], worst, worstHistory);
    check(conservativeSame,
          "scene Y conservative depth keeps every visible pixel of the run without it");
}

void CheckVolumetricFogLightFunction(const VolumetricFogSceneReadback& on,
                                     const VolumetricFogSceneReadback& lightFunction,
                                     VolumetricFogSceneCheck check) noexcept {
    check(on.present && lightFunction.present, "scene Y light function run reads back");
    if (!on.present || !lightFunction.present) {
        return;
    }

    for (rocks::uint32 path = 0; path < VolumetricFogSceneViewCount; ++path) {
        const rocks::Vec3d ray =
            SceneYPixelRay(lightFunction.views[path], SceneYSkyClearX, SceneYSkyRow);
        const rocks::Vec3d clear =
            SceneYPixelColor(lightFunction, path, SceneYSkyClearX, SceneYSkyRow);
        const rocks::Vec3d expected = SceneYSkyExpected(lightFunction, path, ray);
        const rocks::Vec3d unmasked = SceneYPixelColor(on, path, SceneYSkyClearX, SceneYSkyRow);
        printf(
            "    scene Y light function %s: clear sky %.4f (CPU %.4f, without %.4f, scale %.4f)\n",
            path == 0 ? "forward" : "deferred", clear.x, expected.x, unmasked.x,
            lightFunction.lightFunctionScale);
        check(SceneYNear(clear, expected),
              "scene Y light function scales the volumetric fog like the CPU column");
        check(clear.x < unmasked.x, "scene Y light function darkens the volumetric fog");
    }
}

void CheckVolumetricFogCloudShadow(const VolumetricFogSceneReadback& on,
                                   const VolumetricFogSceneReadback& cloud,
                                   const VolumetricFogSceneReadback& noVolumetric,
                                   VolumetricFogSceneCheck check) noexcept {
    const bool present = on.present && cloud.present && noVolumetric.present;
    check(present, "scene Y cloud shadow runs read back");
    if (!present) {
        return;
    }

    check(cloud.cloudShadowMap && noVolumetric.cloudShadowMap,
          "scene Y cloud shadow runs make the atmospheric light 0 cloud shadow map");
    for (rocks::uint32 path = 0; path < VolumetricFogSceneViewCount; ++path) {
        const rocks::Vec3d ray = SceneYPixelRay(cloud.views[path], SceneYSkyClearX, SceneYSkyRow);
        const rocks::Vec3d shadowed = SceneYPixelColor(cloud, path, SceneYSkyClearX, SceneYSkyRow);
        const rocks::Vec3d expected = SceneYSkyExpected(cloud, path, ray);
        const rocks::Vec3d unshadowed =
            SceneYPixelColor(noVolumetric, path, SceneYSkyClearX, SceneYSkyRow);
        const rocks::Vec3d unshadowedExpected = SceneYSkyExpected(noVolumetric, path, ray);
        const rocks::Vec3d without = SceneYPixelColor(on, path, SceneYSkyClearX, SceneYSkyRow);
        printf("    scene Y cloud shadow %s: clear sky %.4f (CPU %.4f, scale %.4f), without "
               "volumetric shadow %.4f (CPU %.4f), without cloud %.4f\n",
               path == 0 ? "forward" : "deferred", shadowed.x, expected.x, cloud.cloudShadowScale,
               unshadowed.x, unshadowedExpected.x, without.x);
        check(SceneYNear(shadowed, expected),
              "scene Y cloud shadow scales the directional volumetric fog by lerp(1, T, surface "
              "strength) like the CPU column");
        check(shadowed.x < without.x && shadowed.x < unshadowed.x,
              "scene Y cloud shadow darkens the volumetric fog");
        check(SceneYNear(unshadowed, unshadowedExpected),
              "scene Y light without volumetric shadow ignores the cloud shadow in the volumetric "
              "fog");
    }
}

void CheckVolumetricFogSky(const VolumetricFogSceneReadback& on,
                           const VolumetricFogSceneReadback& sky,
                           const VolumetricFogSceneReadback& skyOverride,
                           VolumetricFogSceneCheck check) noexcept {
    check(on.present && sky.present && skyOverride.present && sky.sky && skyOverride.sky,
          "scene Y sky runs read back");
    if (!on.present || !sky.present || !skyOverride.present || !sky.sky || !skyOverride.sky) {
        return;
    }

    const char* const pathNames[VolumetricFogSceneViewCount] = {"forward", "deferred"};
    for (rocks::uint32 path = 0; path < VolumetricFogSceneViewCount; ++path) {
        const auto& ambient = skyOverride.fogConstants[path].skyAtmosphereAmbient;
        check(ambient.x == 0.0f && ambient.y == 0.0f && ambient.z == 0.0f,
              "scene Y has no sky atmosphere ambient (the override CPU column leaves it out)");
        const rocks::Vec3d ray = SceneYPixelRay(sky.views[path], SceneYSkyClearX, SceneYSkyRow);
        const rocks::Vec3d clear = SceneYPixelColor(sky, path, SceneYSkyClearX, SceneYSkyRow);
        const rocks::Vec3d expected = SceneYSkyExpected(sky, path, ray);
        const rocks::Vec3d without = SceneYPixelColor(on, path, SceneYSkyClearX, SceneYSkyRow);
        const rocks::Vec3d overrideRay =
            SceneYPixelRay(skyOverride.views[path], SceneYSkyClearX, SceneYSkyRow);
        const rocks::Vec3d overridden =
            SceneYPixelColor(skyOverride, path, SceneYSkyClearX, SceneYSkyRow);
        const rocks::Vec3d overrideExpected = SceneYSkyExpected(skyOverride, path, overrideRay);
        printf("    scene Y sky %s: clear sky %.4f (CPU %.4f, without sky %.4f), override %.4f "
               "(CPU %.4f)\n",
               pathNames[path], clear.x, expected.x, without.x, overridden.x, overrideExpected.x);
        if (!SceneYNear(clear, expected)) {
            SceneYReport("sky", pathNames[path], clear, expected);
        }

        check(SceneYNear(clear, expected),
              "scene Y sky light scatters into the volumetric fog like the CPU column");
        check(clear.x - without.x > SceneYSkyMinContribution,
              "scene Y sky light brightens the volumetric fog");
        if (!SceneYNear(overridden, overrideExpected)) {
            SceneYReport("sky override", pathNames[path], overridden, overrideExpected);
        }

        check(SceneYNear(overridden, overrideExpected),
              "scene Y fog inscattering colors override the directional and sky light like the "
              "CPU column");
    }
}

} // namespace sandbox
