#include "MaterialSceneVolumetricCloud.h"

#include <Core/Math/Float16.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Renderer/VolumetricCloud.h>
#include <stdio.h>
#include <string.h>

// 장면 CL(볼륨 구름 — Docs/Design/Renderer 44.5b절 VC2) 값·CPU 참조다.
namespace sandbox {

namespace {

// 해(광원 쪽 위)와 밝기다.
const rocks::Vec3d SceneClToLight(0.0, 0.0, 1.0);
constexpr double SceneClLightLevel = 3.0;
// 구름 층(km)이다.
constexpr float SceneClBottomKm = 1.0f;
constexpr float SceneClHeightKm = 1.0f;
// 원본 M_VolumeConstant의 상수(albedo·소멸 1/m·발광)다.
const rocks::Vec3d SceneClAlbedo(0.8, 0.6, 0.4);
constexpr double SceneClExtinction = 0.002;
const rocks::Vec3d SceneClEmissive(0.002, 0.0, 0.0);
// reversed-Z 근평면 장치 깊이와 하늘 깊이(cm — 셰이더처럼 65504 km에서 잘린다)다.
constexpr double SceneClNearDeviceDepth = 1.0;
constexpr double SceneClSkyDepthCm = 1.0e13;
// 대조할 추적 텍셀(상자에서 먼 곳)이다.
constexpr rocks::int32 SceneClTexels[][2] = {{16, 16},   {40, 100}, {100, 40},
                                             {110, 110}, {64, 20},  {20, 64}};
// 상자 가운데 픽셀과 상자 반 폭 안쪽(px)이다.
constexpr rocks::int32 SceneClBoxPixel = 128;
constexpr rocks::int32 SceneClBoxInner = 8;
// 상자에서 먼 하늘 픽셀로 볼 거리(px — 상자 투영 반 폭 약 16 + 추적 텍셀 둘)다.
constexpr rocks::int32 SceneClSkyDistance = 24;
// 대조 허용 오차(RGBA16Float — 상대 2%, 절대 2e-3), 깊이(km — RG16Float), 같음 허용 오차,
// 합성(bilinear 업샘플 — 상대 5%)이다.
constexpr double SceneClRelativeTolerance = 0.02;
constexpr double SceneClAbsoluteTolerance = 2.0e-3;
constexpr double SceneClDepthToleranceKm = 0.01;
constexpr double SceneClSameTolerance = 1.0e-3;
constexpr double SceneClComposeRelativeTolerance = 0.05;
constexpr double SceneClKmToCm = 100000.0;

double SceneClHalfAt(const rocks::Array<rocks::uint8>& bytes, rocks::usize index) noexcept {
    rocks::uint16 half = 0;
    memcpy(&half, bytes.Data() + index * 2, sizeof(half));
    return rocks::Float16{half}.ToFloat();
}

rocks::Vec4d SceneClRgba(const rocks::Array<rocks::uint8>& bytes, rocks::int32 width,
                         rocks::int32 x, rocks::int32 y) noexcept {
    const rocks::usize pixel = static_cast<rocks::usize>(y) * width + x;
    return rocks::Vec4d(SceneClHalfAt(bytes, pixel * 4), SceneClHalfAt(bytes, pixel * 4 + 1),
                        SceneClHalfAt(bytes, pixel * 4 + 2), SceneClHalfAt(bytes, pixel * 4 + 3));
}

rocks::Vec2d SceneClRg(const rocks::Array<rocks::uint8>& bytes, rocks::int32 width, rocks::int32 x,
                       rocks::int32 y) noexcept {
    const rocks::usize pixel = static_cast<rocks::usize>(y) * width + x;
    return rocks::Vec2d(SceneClHalfAt(bytes, pixel * 2), SceneClHalfAt(bytes, pixel * 2 + 1));
}

// 장면 픽셀 위치(픽셀 중심이 아닐 수 있다)의 광선이다(셰이더와 같다 — 근평면 점).
rocks::Vec3d SceneClRay(const rocks::render::RenderView& view, double pixelX,
                        double pixelY) noexcept {
    const double ndcX = pixelX / view.renderSize.x * 2.0 - 1.0;
    const double ndcY = 1.0 - pixelY / view.renderSize.y * 2.0;
    const rocks::Vec4d nearPoint = view.clipToTranslatedWorld.TransformVector4(
        rocks::Vec4d(ndcX, ndcY, SceneClNearDeviceDepth, 1.0));
    return rocks::Vec3d(nearPoint.x / nearPoint.w, nearPoint.y / nearPoint.w,
                        nearPoint.z / nearPoint.w)
        .TryNormalize()
        .Value();
}

// 추적 텍셀의 CPU 참조다(추적 픽셀 중심 × 2의 장면 픽셀 위치).
rocks::render::VolumetricCloudLayerReferenceResult
SceneClExpected(const VolumetricCloudSceneReadback& run, rocks::int32 x, rocks::int32 y) noexcept {
    rocks::render::RenderVolumetricCloudDesc cloud = VolumetricCloudSceneCloud();
    rocks::render::VolumetricCloudSettings settings;
    rocks::render::VolumetricCloudLayerReferenceInput input;
    input.layer =
        rocks::render::VolumetricCloudLayerOf(cloud, rocks::render::RenderSkyAtmosphereDesc{});
    input.cameraKm = run.view.cameraLocation * (1.0 / SceneClKmToCm);
    input.direction = SceneClRay(run.view, (x + 0.5) * 2.0, (y + 0.5) * 2.0);
    input.depthCm = SceneClSkyDepthCm;
    input.settings = settings;
    input.sampleCountMax = rocks::render::VolumetricCloudSampleCountMax(settings, cloud, false);
    input.shadowSampleCount = rocks::render::VolumetricCloudShadowSampleCount(settings, cloud);
    input.shadowTracingDistanceCm =
        static_cast<double>(cloud.shadowTracingDistanceKm) * SceneClKmToCm;
    input.stopTracingTransmittanceThreshold = cloud.stopTracingTransmittanceThreshold;
    input.extinction = rocks::Vec3d(SceneClExtinction, SceneClExtinction, SceneClExtinction);
    input.albedo = SceneClAlbedo;
    input.emissive = SceneClEmissive;
    input.lights[0].enabled = true;
    input.lights[0].toLight = SceneClToLight;
    input.lights[0].illuminance =
        rocks::Vec3d(SceneClLightLevel, SceneClLightLevel, SceneClLightLevel);
    input.skyLightBottomVisibility = 1.0 - static_cast<double>(cloud.skyLightCloudBottomOcclusion);
    return rocks::render::EvaluateVolumetricCloudLayerReference(input);
}

bool SceneClNear(double actual, double expected, double relative, double absolute) noexcept {
    return rocks::math::Abs(actual - expected) <= absolute + relative * rocks::math::Abs(expected);
}

bool SceneClNearColor(const rocks::Vec4d& actual, const rocks::Vec4d& expected, double relative,
                      double absolute) noexcept {
    return SceneClNear(actual.x, expected.x, relative, absolute) &&
           SceneClNear(actual.y, expected.y, relative, absolute) &&
           SceneClNear(actual.z, expected.z, relative, absolute) &&
           SceneClNear(actual.w, expected.w, relative, absolute);
}

} // namespace

rocks::render::RenderLightDesc VolumetricCloudSceneSun() noexcept {
    rocks::render::RenderLightDesc light;
    light.kind = rocks::render::RenderLightKind::Directional;
    light.direction = SceneClToLight;
    light.tangent = rocks::Vec3d(1.0, 0.0, 0.0);
    light.color = rocks::Vec3d(SceneClLightLevel, SceneClLightLevel, SceneClLightLevel);
    light.castShadows = false;
    light.atmosphereSunLightIndex = 0;
    return light;
}

rocks::render::RenderVolumetricCloudDesc VolumetricCloudSceneCloud() noexcept {
    rocks::render::RenderVolumetricCloudDesc cloud;
    cloud.present = true;
    cloud.layerBottomAltitudeKm = SceneClBottomKm;
    cloud.layerHeightKm = SceneClHeightKm;
    cloud.groundAlbedo = rocks::Vec3d(0.4, 0.4, 0.4);
    return cloud;
}

void CheckVolumetricCloudScene(
    const VolumetricCloudSceneReadback (&runs)[VolumetricCloudSceneRunCount],
    VolumetricCloudSceneCheck check) noexcept {
    const VolumetricCloudSceneReadback& noCloud = runs[0];
    const VolumetricCloudSceneReadback& cloud = runs[1];
    const rocks::usize traceTexels =
        static_cast<rocks::usize>(cloud.traceSize.x) * static_cast<rocks::usize>(cloud.traceSize.y);
    check(noCloud.present && cloud.present && cloud.cloudColor.Size() == traceTexels * 8 &&
              cloud.cloudDepth.Size() == traceTexels * 4,
          "scene CL runs read back with the volumetric cloud tracing textures");
    if (!noCloud.present || !cloud.present || cloud.cloudColor.Size() != traceTexels * 8 ||
        cloud.cloudDepth.Size() != traceTexels * 4) {
        return;
    }

    // (1) 추적 텍셀이 CPU 층 참조와 같다.
    bool traceMatches = true;
    double centerLuminance = 0.0;
    double centerTransmittance = 0.0;
    for (const auto& texel : SceneClTexels) {
        const rocks::Vec4d actual =
            SceneClRgba(cloud.cloudColor, cloud.traceSize.x, texel[0], texel[1]);
        const rocks::Vec2d actualDepth =
            SceneClRg(cloud.cloudDepth, cloud.traceSize.x, texel[0], texel[1]);
        const rocks::render::VolumetricCloudLayerReferenceResult expected =
            SceneClExpected(cloud, texel[0], texel[1]);
        const bool colorOk = SceneClNearColor(actual, expected.color, SceneClRelativeTolerance,
                                              SceneClAbsoluteTolerance);
        const bool depthOk =
            SceneClNear(actualDepth.x, expected.depthKm.x, 0.0, SceneClDepthToleranceKm);
        if (!colorOk || !depthOk) {
            printf("    scene CL texel (%d, %d): (%.5f, %.5f, %.5f, %.5f) front %.4f km expected "
                   "(%.5f, %.5f, %.5f, %.5f) front %.4f km\n",
                   texel[0], texel[1], actual.x, actual.y, actual.z, actual.w, actualDepth.x,
                   expected.color.x, expected.color.y, expected.color.z, expected.color.w,
                   expected.depthKm.x);
        }

        traceMatches = traceMatches && colorOk && depthOk;
        centerLuminance = actual.x;
        centerTransmittance = actual.w;
    }

    check(traceMatches && centerLuminance > SceneClAbsoluteTolerance && centerTransmittance < 1.0,
          "scene CL traced cloud luminance, transmittance and front depth match the CPU layer "
          "reference");

    // (2)·(3)·(4) 합성: 하늘 픽셀은 추적 휘도(배경 0), 상자 안쪽은 구름 없는 run과 같다.
    bool composeMatches = true;
    bool boxSame = true;
    bool noCloudSkyBlack = true;
    rocks::uint32 skyPixels = 0;
    for (rocks::int32 y = 1; y + 1 < cloud.size.y; y += 2) {
        for (rocks::int32 x = 1; x + 1 < cloud.size.x; x += 2) {
            const rocks::Vec4d scene = SceneClRgba(cloud.color, cloud.size.x, x, y);
            const rocks::Vec4d reference = SceneClRgba(noCloud.color, noCloud.size.x, x, y);
            const rocks::int32 dx = rocks::math::Abs(x - SceneClBoxPixel);
            const rocks::int32 dy = rocks::math::Abs(y - SceneClBoxPixel);
            if (dx < SceneClBoxInner && dy < SceneClBoxInner) {
                boxSame = boxSame && SceneClNear(scene.x, reference.x, 0.0, SceneClSameTolerance) &&
                          SceneClNear(scene.y, reference.y, 0.0, SceneClSameTolerance);
                continue;
            }

            if (dx < SceneClSkyDistance && dy < SceneClSkyDistance) {
                continue;
            }

            ++skyPixels;
            noCloudSkyBlack = noCloudSkyBlack && reference.x == 0.0 && reference.y == 0.0;
            // 홀수 픽셀은 추적 텍셀 (x / 2, y / 2)의 bilinear 몫이 3/4이다 — 넓은 영역이라 텍셀
            // 값과 같다.
            const rocks::Vec4d traced =
                SceneClRgba(cloud.cloudColor, cloud.traceSize.x, x / 2, y / 2);
            composeMatches =
                composeMatches && SceneClNear(scene.x, traced.x, SceneClComposeRelativeTolerance,
                                              SceneClAbsoluteTolerance);
        }
    }

    check(skyPixels > 0 && composeMatches,
          "scene CL composes the traced cloud luminance over the black sky");
    check(boxSame, "scene CL keeps the box in front of the cloud layer unchanged");
    check(noCloudSkyBlack, "scene CL sky without a cloud stays black");
    printf("    scene CL: traced (%.4f, T %.4f), sky pixels %u\n", centerLuminance,
           centerTransmittance, skyPixels);
}

} // namespace sandbox
