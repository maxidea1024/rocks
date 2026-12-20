#include "MaterialSceneHeterogeneousVolume.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Renderer/HeterogeneousVolume.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// 장면 HV(이종 볼륨 — Docs/Design/Renderer 47.5b절 HV2) 값·CPU 참조다.
namespace sandbox {

namespace {

// 해(광원 쪽 위)와 밝기다.
const rocks::Vec3d SceneHvToLight(0.0, 0.0, 1.0);
constexpr double SceneHvLightLevel = 3.0;
// 원본 M_VolumeConstant의 상수(albedo·소멸 1/local unit·발광)다.
const rocks::Vec3 SceneHvAlbedo(0.8f, 0.6f, 0.4f);
constexpr float SceneHvExtinction = 0.002f;
const rocks::Vec3 SceneHvEmissive(0.002f, 0.0f, 0.0f);
// reversed-Z 근평면 장치 깊이다.
constexpr double SceneHvNearDeviceDepth = 1.0;
// 가운데 표본 픽셀과 볼륨에서 먼 픽셀의 가운데 거리(px — 볼륨 투영 반 폭 약 20 + 여유)다.
constexpr rocks::int32 SceneHvCenterPixel = 128;
constexpr rocks::int32 SceneHvFarDistance = 48;
// 대조 허용 오차(47.5b절 상대 1e−2 — RGBA16Float 반올림 몫 절대 1e−4)와 같음 허용 오차다.
constexpr double SceneHvRelativeTolerance = 1.0e-2;
// 축소 2 run(47.5d절 HV5 — 업샘플·필터 뒤)의 상대 허용 오차다.
constexpr double SceneHvDownsampledTolerance = 3.0e-2;
constexpr double SceneHvAbsoluteTolerance = 1.0e-4;
constexpr double SceneHvSameTolerance = 1.0e-4;
// 그림자 run(47.5e절 HV6a) 바닥 픽셀 비의 허용 오차(그림자 안·밖)와 그림자 밖 표본 위치(바닥 위
// box 발자국에서 y로 400 떨어진 곳)다.
constexpr double SceneHvShadowTolerance = 3.0e-2;
constexpr double SceneHvLitTolerance = 1.0e-2;
constexpr double SceneHvLitOffsetY = 700.0;
// preshading run(47.5f절 HV7a)의 상대 허용 오차다(R11G11B10Float 가수 6 bit 반올림).
constexpr double SceneHvPreshadingTolerance = 2.0e-2;
// 반투명 판(원본 M_TranslucentCloudFogging)의 발광·opacity다.
const rocks::Vec3d SceneHvPlaneEmissive(0.2, 0.3, 0.4);
constexpr double SceneHvPlaneOpacity = 0.5;

double SceneHvHalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::Vec3d SceneHvPixel(const HeterogeneousVolumeSceneReadback& run, rocks::int32 x,
                          rocks::int32 y) noexcept {
    const rocks::usize pixel = static_cast<rocks::usize>(y) * run.size.x + x;
    return rocks::Vec3d(SceneHvHalfAt(run.color, pixel * 4),
                        SceneHvHalfAt(run.color, pixel * 4 + 1),
                        SceneHvHalfAt(run.color, pixel * 4 + 2));
}

// 픽셀 중심의 카메라 광선 방향이다(AA 없음 — jitter 0).
rocks::Vec3d SceneHvRay(const rocks::render::RenderView& view, rocks::int32 x,
                        rocks::int32 y) noexcept {
    const double ndcX = (x + 0.5) / view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - (y + 0.5) / view.renderSize.y * 2.0;
    const rocks::Vec4d nearPoint = view.clipToTranslatedWorld.TransformVector4(
        rocks::Vec4d(ndcX, ndcY, SceneHvNearDeviceDepth, 1.0));
    return rocks::Vec3d(nearPoint.x / nearPoint.w, nearPoint.y / nearPoint.w,
                        nearPoint.z / nearPoint.w)
        .TryNormalize()
        .Value();
}

// 카메라 광선이 바닥 윗면과 만나는 점이 target에 가장 가까운 픽셀이다.
rocks::IntVec2 SceneHvFloorPixel(const HeterogeneousVolumeSceneReadback& run,
                                 const rocks::Vec3d& target) noexcept {
    const double top = HeterogeneousVolumeSceneFloorCenter.z + HeterogeneousVolumeSceneFloorHalf.z;
    const rocks::Vec3d camera = run.view.cameraLocation;
    rocks::IntVec2 best(-1, -1);
    double bestDistance = 0.0;
    for (rocks::int32 y = 0; y < run.size.y; ++y) {
        for (rocks::int32 x = 0; x < run.size.x; ++x) {
            const rocks::Vec3d ray = SceneHvRay(run.view, x, y);
            if (ray.z >= 0.0) {
                continue;
            }

            const rocks::Vec3d hit = camera + ray * ((top - camera.z) / ray.z);
            const double distance = (hit - target).Length();
            if (best.x < 0 || distance < bestDistance) {
                best = rocks::IntVec2(x, y);
                bestDistance = distance;
            }
        }
    }

    return best;
}

// 두 run 같은 픽셀의 RGB 합 비다(분모가 0이면 −1).
double SceneHvRatio(const HeterogeneousVolumeSceneReadback& run,
                    const HeterogeneousVolumeSceneReadback& reference,
                    rocks::IntVec2 pixel) noexcept {
    const rocks::Vec3d a = SceneHvPixel(run, pixel.x, pixel.y);
    const rocks::Vec3d b = SceneHvPixel(reference, pixel.x, pixel.y);
    const double denominator = b.x + b.y + b.z;
    return denominator > SceneHvAbsoluteTolerance ? (a.x + a.y + a.z) / denominator : -1.0;
}

// 셰이더와 같은 단계 적분이다(local 공간 — 배율이 고르니 방향은 world와 같다, 조명 캐시는 run
// 방식 — 47.5c절).
rocks::Vec3d SceneHvExpected(const HeterogeneousVolumeSceneReadback& run, rocks::int32 x,
                             rocks::int32 y) noexcept {
    const rocks::Vec3d ray = SceneHvRay(run.view, x, y);
    const rocks::Vec3d origin = (run.view.cameraLocation - HeterogeneousVolumeSceneCenter) /
                                HeterogeneousVolumeSceneWorldPerLocal;
    const rocks::Vec3 localOrigin(static_cast<float>(origin.x), static_cast<float>(origin.y),
                                  static_cast<float>(origin.z));
    const rocks::Vec3 direction(static_cast<float>(ray.x), static_cast<float>(ray.y),
                                static_cast<float>(ray.z));
    const float half = static_cast<float>(HeterogeneousVolumeSceneResolution) * 0.5f;
    const rocks::Vec3 extent(half, half, half);
    const rocks::IntVec3 resolution(HeterogeneousVolumeSceneResolution,
                                    HeterogeneousVolumeSceneResolution,
                                    HeterogeneousVolumeSceneResolution);
    rocks::render::HeterogeneousVolumeSettings settings;
    settings.lightingCacheMode = HeterogeneousVolumeSceneCacheMode(run.mode);
    const rocks::render::RenderHeterogeneousVolumeDesc desc =
        HeterogeneousVolumeSceneVolume(rocks::render::RenderMaterialId{}, true, run.mode);
    const rocks::Vec3 center(0.0f, 0.0f, 0.0f);
    const rocks::render::HeterogeneousVolumeHit hit =
        rocks::render::IntersectHeterogeneousVolumeBox(localOrigin, direction, center, extent);
    if (!hit.hit) {
        return rocks::Vec3d();
    }

    const float stepSize = rocks::render::HeterogeneousVolumeStepSize(
        direction, settings.stepSize, desc.stepFactor, extent, resolution);
    const rocks::render::HeterogeneousVolumeSteps steps =
        rocks::render::HeterogeneousVolumeStepCount(hit.tMin, hit.tMax, stepSize, extent,
                                                    settings.maxStepCount);
    rocks::render::HeterogeneousVolumeReferenceMedium medium;
    medium.extinction = rocks::Vec3(SceneHvExtinction, SceneHvExtinction, SceneHvExtinction);
    medium.albedo = SceneHvAlbedo;
    medium.emission = SceneHvEmissive;
    const float level = static_cast<float>(SceneHvLightLevel);
    medium.lightLuminance = rocks::Vec3(level, level, level);
    medium.toLight = rocks::Vec3(0.0f, 0.0f, 1.0f);
    medium.shadowTransmittance = true;
    rocks::render::HeterogeneousVolumeReferenceShadow shadow;
    shadow.stepSize = settings.shadowStepSize;
    shadow.stepFactor = desc.shadowStepFactor;
    shadow.resolution = resolution;
    shadow.maxStepCount = settings.maxStepCount;
    shadow.distance = static_cast<float>(rocks::render::HeterogeneousVolumeDirectionalShadowLength /
                                         HeterogeneousVolumeSceneWorldPerLocal);
    rocks::render::HeterogeneousVolumeReferenceCache cache;
    cache.mode = rocks::render::HeterogeneousVolumeLightingCacheMode(settings);
    cache.resolution = rocks::render::HeterogeneousVolumeLightingCacheResolution(desc, settings);
    cache.voxelBias = desc.shadowBiasFactor;
    cache.transmittanceDistance =
        static_cast<float>(settings.maxShadowTraceDistance / HeterogeneousVolumeSceneWorldPerLocal);
    const rocks::render::HeterogeneousVolumeReferenceResult result =
        rocks::render::EvaluateHeterogeneousVolumeBox(localOrigin, direction, center, extent,
                                                      medium, steps, 0.0f, shadow, cache);
    const double preExposure = run.view.preExposure;
    return rocks::Vec3d(result.radiance.x, result.radiance.y, result.radiance.z) * preExposure;
}

bool SceneHvNear(const rocks::Vec3d& actual, const rocks::Vec3d& expected, double relative,
                 double absolute) noexcept {
    const double a[3] = {actual.x, actual.y, actual.z};
    const double e[3] = {expected.x, expected.y, expected.z};
    for (rocks::uint32 channel = 0; channel < 3; ++channel) {
        if (rocks::math::Abs(a[channel] - e[channel]) >
            absolute + relative * rocks::math::Abs(e[channel])) {
            return false;
        }
    }

    return true;
}

// 두 run의 모든 픽셀이 같은가다.
bool SceneHvSame(const HeterogeneousVolumeSceneReadback& run,
                 const HeterogeneousVolumeSceneReadback& reference) noexcept {
    for (rocks::int32 y = 0; y < run.size.y; ++y) {
        for (rocks::int32 x = 0; x < run.size.x; ++x) {
            if (!SceneHvNear(SceneHvPixel(run, x, y), SceneHvPixel(reference, x, y), 0.0,
                             SceneHvSameTolerance)) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

rocks::int32 HeterogeneousVolumeSceneCacheMode(HeterogeneousVolumeSceneMode mode) noexcept {
    switch (mode) {
    case HeterogeneousVolumeSceneMode::LightingCacheOff:
        return 0;
    case HeterogeneousVolumeSceneMode::TransmittanceCache:
        return 1;
    default:
        return 2;
    }
}

bool HeterogeneousVolumeSceneShadowRun(HeterogeneousVolumeSceneMode mode) noexcept {
    return mode == HeterogeneousVolumeSceneMode::Shadow ||
           mode == HeterogeneousVolumeSceneMode::ShadowOff ||
           mode == HeterogeneousVolumeSceneMode::ShadowAvsm ||
           mode == HeterogeneousVolumeSceneMode::SelfShadowAvsm ||
           mode == HeterogeneousVolumeSceneMode::VoxelGridShadow;
}

bool HeterogeneousVolumeSceneTranslucentRun(HeterogeneousVolumeSceneMode mode) noexcept {
    return mode == HeterogeneousVolumeSceneMode::TranslucentFront ||
           mode == HeterogeneousVolumeSceneMode::TranslucentFrontComposite ||
           mode == HeterogeneousVolumeSceneMode::TranslucentFrontAvsm ||
           mode == HeterogeneousVolumeSceneMode::VoxelGridCameraMap;
}

rocks::render::RenderLightDesc
HeterogeneousVolumeSceneSun(HeterogeneousVolumeSceneMode mode) noexcept {
    rocks::render::RenderLightDesc light;
    light.kind = rocks::render::RenderLightKind::Directional;
    light.direction = SceneHvToLight;
    light.tangent = rocks::Vec3d(1.0, 0.0, 0.0);
    light.color = rocks::Vec3d(SceneHvLightLevel, SceneHvLightLevel, SceneHvLightLevel);
    // 볼륨 그림자 맵은 동적 그림자가 있는 광원에만 만든다(47.5e절 — 그림자 run).
    light.castShadows = HeterogeneousVolumeSceneShadowRun(mode);
    light.castVolumetricShadow = true;
    return light;
}

rocks::render::RenderHeterogeneousVolumeDesc
HeterogeneousVolumeSceneVolume(rocks::render::RenderMaterialId material, bool visible,
                               HeterogeneousVolumeSceneMode mode) noexcept {
    rocks::render::RenderHeterogeneousVolumeDesc desc;
    const bool shadowRun = HeterogeneousVolumeSceneShadowRun(mode);
    const double resolutionHalf = HeterogeneousVolumeSceneResolution * 0.5;
    const double localHalf = shadowRun ? HeterogeneousVolumeSceneShadowExtent : resolutionHalf;
    // world 반 크기(300)는 같다.
    const double worldPerLocal = HeterogeneousVolumeSceneWorldPerLocal * resolutionHalf / localHalf;
    const float half = static_cast<float>(localHalf);
    desc.localToWorld =
        rocks::Mat4d::Scale(rocks::Vec3d(worldPerLocal, worldPerLocal, worldPerLocal)) *
        rocks::Mat4d::Translation(HeterogeneousVolumeSceneCenter);
    desc.localBoundsOrigin = rocks::Vec3(0.0f, 0.0f, 0.0f);
    desc.localBoundsExtent = rocks::Vec3(half, half, half);
    desc.voxelResolution =
        rocks::IntVec3(HeterogeneousVolumeSceneResolution, HeterogeneousVolumeSceneResolution,
                       HeterogeneousVolumeSceneResolution);
    desc.pivotAtCentroid = true;
    desc.minimumVoxelSize = static_cast<float>(HeterogeneousVolumeSceneWorldPerLocal);
    desc.material = material;
    desc.visible = visible;
    // 격자 카메라 맵 run(47.5f절 HV7b1)과 격자 디버그 보기 run(HV7b2)은 격자에 들도록
    // castShadow다(해는 그림자 없음).
    desc.castShadow = shadowRun || mode == HeterogeneousVolumeSceneMode::VoxelGridCameraMap ||
                      mode == HeterogeneousVolumeSceneMode::VoxelGridDebug;
    return desc;
}

void CheckHeterogeneousVolumeScene(
    const HeterogeneousVolumeSceneReadback (&runs)[HeterogeneousVolumeSceneRunCount],
    HeterogeneousVolumeSceneCheck check) noexcept {
    bool present = true;
    for (const HeterogeneousVolumeSceneReadback& run : runs) {
        present = present && run.present;
    }

    check(present, "scene HV runs read back");
    if (!present) {
        return;
    }

    const HeterogeneousVolumeSceneReadback& none = runs[0];
    const HeterogeneousVolumeSceneReadback& volume = runs[1];
    const rocks::Vec3d without = SceneHvPixel(none, SceneHvCenterPixel, SceneHvCenterPixel);
    // (1) 볼륨 run 셋(캐시 2·0·1)의 가운데 픽셀이 같은 방식의 CPU 참조와 같고 볼륨 없는 run보다
    // 밝다(발광 빨강).
    const struct {
        const HeterogeneousVolumeSceneReadback* run;
        const char* what;
        double tolerance;
    } lit[] = {{&runs[1], "scene HV in-scattering cache matches the CPU reference at the center",
                SceneHvRelativeTolerance},
               {&runs[5], "scene HV without a lighting cache matches the CPU reference",
                SceneHvRelativeTolerance},
               {&runs[6], "scene HV transmittance cache matches the CPU reference",
                SceneHvRelativeTolerance},
               {&runs[7], "scene HV downsampled by 2 matches the CPU reference after upsampling",
                SceneHvDownsampledTolerance}};
    rocks::Vec3d actual;
    rocks::Vec3d expected;
    for (const auto& entry : lit) {
        const rocks::Vec3d pixel = SceneHvPixel(*entry.run, SceneHvCenterPixel, SceneHvCenterPixel);
        const rocks::Vec3d reference =
            SceneHvExpected(*entry.run, SceneHvCenterPixel, SceneHvCenterPixel);
        const bool matches =
            SceneHvNear(pixel, reference, entry.tolerance, SceneHvAbsoluteTolerance);
        if (!matches) {
            printf("    scene HV center (mode %u, cache %d): (%.6f, %.6f, %.6f) expected (%.6f, "
                   "%.6f, %.6f)\n",
                   static_cast<unsigned>(entry.run->mode),
                   HeterogeneousVolumeSceneCacheMode(entry.run->mode), pixel.x, pixel.y, pixel.z,
                   reference.x, reference.y, reference.z);
        }

        check(matches && pixel.x > without.x + SceneHvAbsoluteTolerance, entry.what);
        if (entry.run == &volume) {
            actual = pixel;
            expected = reference;
        }
    }

    // (2) 볼륨에서 먼 픽셀이다.
    rocks::uint32 farPixels = 0;
    bool farSame = true;
    for (rocks::int32 y = 0; y < volume.size.y; ++y) {
        for (rocks::int32 x = 0; x < volume.size.x; ++x) {
            if (rocks::math::Abs(x - SceneHvCenterPixel) < SceneHvFarDistance &&
                rocks::math::Abs(y - SceneHvCenterPixel) < SceneHvFarDistance) {
                continue;
            }

            ++farPixels;
            farSame = farSame && SceneHvNear(SceneHvPixel(volume, x, y), SceneHvPixel(none, x, y),
                                             0.0, SceneHvSameTolerance);
        }
    }

    check(farPixels > 0 && farSame, "scene HV leaves pixels away from the volume unchanged");
    // (3) 그리지 않는 run들이다.
    check(SceneHvSame(runs[2], none), "scene HV show flag off draws no volume");
    check(SceneHvSame(runs[3], none), "scene HV Forward+ view draws no volume");
    check(SceneHvSame(runs[4], none), "scene HV hidden volume draws nothing");
    // (4) 그림자 run(47.5e절 HV6a·HV6b)이다: 해가 바로 위라 box 밑 바닥은 box 높이 전체를 지난
    // 빛을 받는다.
    const HeterogeneousVolumeSceneReadback& shadowed = runs[8];
    const HeterogeneousVolumeSceneReadback& unshadowed = runs[9];
    const double top = HeterogeneousVolumeSceneFloorCenter.z + HeterogeneousVolumeSceneFloorHalf.z;
    const rocks::Vec3d under(HeterogeneousVolumeSceneCenter.x, HeterogeneousVolumeSceneCenter.y,
                             top);
    const rocks::Vec3d beside = under + rocks::Vec3d(0.0, SceneHvLitOffsetY, 0.0);
    const rocks::IntVec2 underPixel = SceneHvFloorPixel(shadowed, under);
    const rocks::IntVec2 besidePixel = SceneHvFloorPixel(shadowed, beside);
    const double transmittance =
        exp(-static_cast<double>(SceneHvExtinction) * 2.0 * HeterogeneousVolumeSceneShadowExtent);
    const bool pixels = underPixel.x >= 0 && besidePixel.x >= 0;
    const struct {
        const HeterogeneousVolumeSceneReadback* run;
        const char* under;
        const char* beside;
    } shadowRuns[] = {{&shadowed,
                       "scene HV shadow dims the floor under the volume by the CPU transmittance",
                       "scene HV shadow leaves the floor beside the volume lit"},
                      {&runs[10],
                       "scene HV AVSM shadow dims the floor under the volume by the CPU "
                       "transmittance",
                       "scene HV AVSM shadow leaves the floor beside the volume lit"},
                      {&runs[11],
                       "scene HV AVSM self-shadow run dims the floor under the volume by the CPU "
                       "transmittance",
                       "scene HV AVSM self-shadow run leaves the floor beside the volume lit"},
                      {&runs[18],
                       "scene HV voxel grid shadow dims the floor under the volume by the CPU "
                       "transmittance",
                       "scene HV voxel grid shadow leaves the floor beside the volume lit"}};
    for (const auto& entry : shadowRuns) {
        const double underRatio = pixels ? SceneHvRatio(*entry.run, unshadowed, underPixel) : -1.0;
        const double besideRatio =
            pixels ? SceneHvRatio(*entry.run, unshadowed, besidePixel) : -1.0;
        check(underRatio >= 0.0 &&
                  rocks::math::Abs(underRatio - transmittance) <= SceneHvShadowTolerance,
              entry.under);
        check(besideRatio >= 0.0 && rocks::math::Abs(besideRatio - 1.0) <= SceneHvLitTolerance,
              entry.beside);
        printf("    scene HV shadow (mode %u): under (%d, %d) ratio %.5f CPU %.5f, beside "
               "(%d, %d) ratio %.5f, maps %u recorded %u setup failures %u AVSM too large %u, "
               "light shadow views %.0f, %s\n",
               static_cast<unsigned>(entry.run->mode), underPixel.x, underPixel.y, underRatio,
               transmittance, besidePixel.x, besidePixel.y, besideRatio, entry.run->shadowMaps,
               entry.run->shadowRecorded, entry.run->shadowSetupFailures,
               entry.run->shadowAvsmTooLarge, static_cast<double>(entry.run->lightShadowViews),
               entry.run->shadowDetail);
    }

    // (5) AVSM 자기 그림자(47.5e절 HV6b — 조명 캐시가 행진 대신 해의 AVSM 맵을 표본)다: 가운데
    // 픽셀이 행진 자기 그림자 run(그림자 끈 run — 같은 장면)과 상대 3e−2 안이다.
    const rocks::Vec3d marched = SceneHvPixel(unshadowed, SceneHvCenterPixel, SceneHvCenterPixel);
    const rocks::Vec3d sampled = SceneHvPixel(runs[11], SceneHvCenterPixel, SceneHvCenterPixel);
    check(SceneHvNear(sampled, marched, SceneHvShadowTolerance, SceneHvAbsoluteTolerance),
          "scene HV AVSM self-shadow matches the marched self-shadow at the center");
    printf("    scene HV AVSM self-shadow: center (%.5f, %.5f, %.5f) marched (%.5f, %.5f, %.5f)\n",
           sampled.x, sampled.y, sampled.z, marched.x, marched.y, marched.z);
    // (6) 반투명 합성(47.5e절 HV6c1)이다. 가운데 광선은 box(local 반 크기 8)를 곧게 지난다(투과율
    // exp(−σ·16)).
    const rocks::Vec3d volumeCenter = SceneHvPixel(volume, SceneHvCenterPixel, SceneHvCenterPixel);
    const double centerTransmittance =
        exp(-static_cast<double>(SceneHvExtinction) * HeterogeneousVolumeSceneResolution);
    const rocks::Vec3d plane =
        SceneHvPlaneEmissive * (SceneHvPlaneOpacity * volume.view.preExposure);
    const struct {
        const HeterogeneousVolumeSceneReadback* run;
        rocks::Vec3d expected;
        const char* what;
    } translucentRuns[] = {
        {&runs[12], volumeCenter + plane * centerTransmittance,
         "scene HV without translucency compositing composes the volume over the plane in front"},
        {&runs[13], plane + volumeCenter * (1.0 - SceneHvPlaneOpacity),
         "scene HV composited with translucency keeps the plane in front of the volume"},
        {&runs[14], plane + volumeCenter * (1.0 - SceneHvPlaneOpacity),
         "scene HV composited with translucency through the adaptive camera map keeps the plane "
         "in front of the volume"},
        {&runs[19], plane + volumeCenter * (1.0 - SceneHvPlaneOpacity),
         "scene HV composited with translucency through the voxel grid camera map keeps the "
         "plane in front of the volume"}};
    for (const auto& entry : translucentRuns) {
        const rocks::Vec3d pixel = SceneHvPixel(*entry.run, SceneHvCenterPixel, SceneHvCenterPixel);
        check(
            SceneHvNear(pixel, entry.expected, SceneHvRelativeTolerance, SceneHvAbsoluteTolerance),
            entry.what);
        printf("    scene HV translucency (mode %u): center (%.5f, %.5f, %.5f) expected (%.5f, "
               "%.5f, %.5f)\n",
               static_cast<unsigned>(entry.run->mode), pixel.x, pixel.y, pixel.z, entry.expected.x,
               entry.expected.y, entry.expected.z);
    }

    // (7) 겹친 볼륨(47.5e절 HV6c2)이다: 단일 산란이 AVSM 카메라 맵 투과율을 읽어도 볼륨 하나면 행진
    // 투과율과 같다(상수 매질 — 지수 맞춤이 정확하고 step 위치만큼 다르다).
    const rocks::Vec3d overlapped = SceneHvPixel(runs[15], SceneHvCenterPixel, SceneHvCenterPixel);
    check(SceneHvNear(overlapped, volumeCenter, SceneHvShadowTolerance, SceneHvAbsoluteTolerance),
          "scene HV reading the adaptive camera map transmittance matches the marched volume");
    printf(
        "    scene HV overlapping volumes: center (%.5f, %.5f, %.5f) marched (%.5f, %.5f, %.5f)\n",
        overlapped.x, overlapped.y, overlapped.z, volumeCenter.x, volumeCenter.y, volumeCenter.z);
    // (8) preshading(47.5f절 HV7a)이다: 굽기 해상도가 볼륨 해상도라 step이 live와 같다.
    const rocks::Vec3d preshaded = SceneHvPixel(runs[16], SceneHvCenterPixel, SceneHvCenterPixel);
    check(SceneHvNear(preshaded, volumeCenter, SceneHvPreshadingTolerance,
                      SceneHvAbsoluteTolerance) &&
              preshaded.x > without.x + SceneHvAbsoluteTolerance,
          "scene HV preshading matches the live volume at the center");
    const rocks::Vec3d preshadedR16 =
        SceneHvPixel(runs[17], SceneHvCenterPixel, SceneHvCenterPixel);
    const bool redMatches =
        rocks::math::Abs(preshadedR16.x - volumeCenter.x) <=
        SceneHvAbsoluteTolerance + SceneHvRelativeTolerance * rocks::math::Abs(volumeCenter.x);
    const bool greenBlueClear =
        rocks::math::Abs(preshadedR16.y - without.y) <= SceneHvSameTolerance &&
        rocks::math::Abs(preshadedR16.z - without.z) <= SceneHvSameTolerance;
    check(redMatches && greenBlueClear,
          "scene HV R16Float preshading keeps only the red channel of the baked medium");
    printf("    scene HV preshading: center (%.5f, %.5f, %.5f), R16Float (%.5f, %.5f, %.5f), live "
           "(%.5f, %.5f, %.5f)\n",
           preshaded.x, preshaded.y, preshaded.z, preshadedR16.x, preshadedR16.y, preshadedR16.z,
           volumeCenter.x, volumeCenter.y, volumeCenter.z);
    // (10) 격자 디버그 보기(47.5f절 HV7b2 — debug 2, 표본 행진)다: 휘도 1 − T(노출 전 배율 없음)를
    // alpha 휘도(T)로 장면에 섞는다. 허용은 시작 jitter·마지막 step 하나의 소멸(step = local 1 —
    // 최소 voxel 37.5라 R_top 1)과 상대 1e−2다.
    const rocks::Vec3d debugCenter = SceneHvPixel(runs[20], SceneHvCenterPixel, SceneHvCenterPixel);
    const rocks::Vec3d debugExpected =
        rocks::Vec3d(1.0 - centerTransmittance, 1.0 - centerTransmittance,
                     1.0 - centerTransmittance) +
        without * centerTransmittance;
    const double debugAbsolute = 1.0 - exp(-static_cast<double>(SceneHvExtinction));
    check(SceneHvNear(debugCenter, debugExpected, SceneHvRelativeTolerance, debugAbsolute),
          "scene HV voxel grid debug view shows one minus the CPU transmittance at the center");
    printf("    scene HV voxel grid debug: center (%.5f, %.5f, %.5f) expected (%.5f, %.5f, %.5f)\n",
           debugCenter.x, debugCenter.y, debugCenter.z, debugExpected.x, debugExpected.y,
           debugExpected.z);
    printf("    scene HV: center (%.5f, %.5f, %.5f) CPU (%.5f, %.5f, %.5f), far pixels %u\n",
           actual.x, actual.y, actual.z, expected.x, expected.y, expected.z, farPixels);
}

} // namespace sandbox
