#include "MaterialSceneSky.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>
#include <Renderer/ReflectionCapture.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

// M_SkyDome 원본의 두 emissive다: 보통 view와 capture view다.
constexpr double DomeColor[3] = {0.5, 0.25, 0.125};
constexpr double DomeCaptureColor[3] = {0.125, 0.5, 0.25};
// 실시간 sky light capture의 고정 노출이다.
constexpr double CaptureExposure = 1.0 / 16.0;
constexpr double ColorTolerance = 2.0e-3;
// 다르다고 볼 최소 차이다.
constexpr double DifferentColor = 0.02;
constexpr double PlateDistance = 500.0;
constexpr usize PixelChannels = 4;

double Channel(const Array<uint8>& image, usize texel, usize channel) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data());
    return static_cast<double>(
        platform::PlatformMath::HalfToFloat(halves[texel * PixelChannels + channel]));
}

// 두 화소의 채널 차 가운데 가장 큰 값이다.
double Difference(const Array<uint8>& left, const Array<uint8>& right, usize texel) noexcept {
    double worst = 0.0;
    for (usize channel = 0; channel < 3; ++channel) {
        worst = math::Max(
            worst, math::Abs(Channel(left, texel, channel) - Channel(right, texel, channel)));
    }

    return worst;
}

double DifferenceFrom(const Array<uint8>& image, usize texel, const double (&color)[3],
                      double scale) noexcept {
    double worst = 0.0;
    for (usize channel = 0; channel < 3; ++channel) {
        worst =
            math::Max(worst, math::Abs(Channel(image, texel, channel) - color[channel] * scale));
    }

    return worst;
}

usize PixelIndex(int32 x, int32 y) noexcept {
    return static_cast<usize>(y) * static_cast<usize>(SkySceneSize.x) + static_cast<usize>(x);
}

} // namespace

render::ViewDesc MakeSkySceneView(render::RenderPath path) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = SkySceneSize;
    view.bufferSize = SkySceneSize;
    view.renderPath = path;
    view.realtimeUpdate = true;
    view.motionBlur = false;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    return view;
}

Mat4d SkySceneDomeTransform(SkySceneFrame frame) noexcept {
    // 반 변 100 m 또는 1 km다.
    const double scale = frame == SkySceneFrame::FarDome ? 2000.0 : 200.0;
    return Mat4d::Scale(Vec3d(scale, scale, scale));
}

Mat4d SkyScenePlateTransform() noexcept {
    return Mat4d::Scale(Vec3d(0.1, 3.0, 3.0)) * Mat4d::Translation(Vec3d(PlateDistance, 0.0, 0.0));
}

render::RenderSkyLightDesc SkySceneSkyLight() noexcept {
    render::RenderSkyLightDesc sky;
    sky.present = true;
    sky.realTimeCapture = true;
    sky.lowerHemisphereIsBlack = false;
    sky.cubemapResolution = SkySceneCubeResolution;
    return sky;
}

void CheckSkyScene(const SkySceneImages& images, SkySceneCheck check) noexcept {
    const Array<uint8>& nearDome = images.frames[static_cast<usize>(SkySceneFrame::NearDome)];
    const Array<uint8>& farDome = images.frames[static_cast<usize>(SkySceneFrame::FarDome)];
    const Array<uint8>& noDome = images.frames[static_cast<usize>(SkySceneFrame::NoDome)];
    const Array<uint8>& noFog = images.frames[static_cast<usize>(SkySceneFrame::NoFog)];

    // 판은 화면 가운데 약 ±30 cm ÷ 5 m라 바깥 여덟 화소 띠는 모두 하늘이다.
    constexpr int32 Border = 8;
    double distanceError = 0.0;
    double unfoggedError = 0.0;
    double fogChange = 1.0;
    double atmosphereChange = 1.0;
    for (int32 y = 0; y < SkySceneSize.y; ++y) {
        for (int32 x = 0; x < SkySceneSize.x; ++x) {
            if (x >= Border && x < SkySceneSize.x - Border && y >= Border &&
                y < SkySceneSize.y - Border) {
                continue;
            }

            const usize pixel = PixelIndex(x, y);
            distanceError = math::Max(distanceError, Difference(nearDome, farDome, pixel));
            unfoggedError = math::Max(unfoggedError, DifferenceFrom(noFog, pixel, DomeColor, 1.0));
            fogChange = math::Min(fogChange, Difference(nearDome, noFog, pixel));
            atmosphereChange = math::Min(atmosphereChange, Difference(nearDome, noDome, pixel));
        }
    }

    printf("    scene SK: dome distance %.5f, dome color %.5f, fog change %.4f, sky change %.4f\n",
           distanceError, unfoggedError, fogChange, atmosphereChange);
    check(distanceError <= ColorTolerance, "scene SK fog on the sky mesh ignores its distance");
    check(unfoggedError <= ColorTolerance, "scene SK sky mesh pixels have no atmosphere on them");
    check(fogChange > DifferentColor, "scene SK fog covers the sky mesh");
    check(atmosphereChange > DifferentColor, "scene SK atmosphere draws the sky without the mesh");

    const usize center = PixelIndex(SkySceneSize.x / 2, SkySceneSize.y / 2);
    const double plateError = Difference(nearDome, noDome, center);
    printf("    scene SK: plate difference %.5f\n", plateError);
    check(plateError <= ColorTolerance && Difference(noFog, nearDome, center) > 0.0 &&
              DifferenceFrom(noFog, center, DomeColor, 1.0) > DifferentColor,
          "scene SK plate stays in front of the sky mesh");

    const usize texels = static_cast<usize>(SkySceneCubeResolution) * SkySceneCubeResolution *
                         render::ReflectionCaptureFaceCount;
    double cubeError = images.cube.Size() == texels * PixelChannels * sizeof(uint16) ? 0.0 : 1.0;
    for (usize texel = 0; cubeError < 1.0 && texel < texels; ++texel) {
        cubeError = math::Max(
            cubeError, DifferenceFrom(images.cube, texel, DomeCaptureColor, CaptureExposure));
    }

    printf("    scene SK: sky light cube error %.5f\n", cubeError);
    check(cubeError <= ColorTolerance,
          "scene SK real-time sky light captures only the sky mesh, in the capture pass color");
}

} // namespace sandbox
