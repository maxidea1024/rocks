#include "MaterialSceneCaptureRefresh.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/Vector4.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

constexpr double CubeSide = 100.0;
constexpr usize PixelChannels = 4;
constexpr usize ColorChannels = 3;

constexpr double WallDistance = 300.0;
constexpr double FloorHeight = -300.0;
constexpr double EmitterNear = -100.0;
constexpr double EmitterFar = -900.0;
constexpr double EmitterWidth = 450.0;
constexpr double BackDistance = -1000.0;
// 발광판의 옆면 거리(EmitterWidth)와 바닥 높이보다 멀어 −X 면만 자른다.
constexpr double FarPlaneDistance = 500.0;
constexpr double InfluenceRadius = 1200.0;

constexpr float BlendFraction = 0.25f;
constexpr float FadeFraction = 0.5f;

// 가장 밝은 화소에 대한 허용 비다(RGBA16Float 두 번의 반올림).
constexpr double Tolerance = 0.005;
constexpr double MinimumPeak = 0.01;
// 두 내용이 이만큼(가장 밝은 화소에 대한 비)은 달라야 대조에 뜻이 있다.
constexpr double MinimumContentChange = 0.2;
constexpr double MinimumFarPlaneChange = 0.03;
constexpr double MinimumSkyChange = 0.005;
constexpr double SkyTolerance = 0.03;
// 같은 내용을 다시 찍은 평균 밝기의 허용 비다.
constexpr double BrightnessTolerance = 0.001;

struct Bounds {
    Vec3d low;
    Vec3d high;
};

double ValueAt(const Array<uint8>& image, usize pixel, usize channel) noexcept {
    const uint16* halves = reinterpret_cast<const uint16*>(image.Data());
    return static_cast<double>(
        platform::PlatformMath::HalfToFloat(halves[pixel * PixelChannels + channel]));
}

} // namespace

render::ViewDesc MakeCaptureRefreshView(render::RenderPath path,
                                        CaptureRefreshFrame frame) noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.nearPlane = 10.0;
    desc.renderSize = CaptureRefreshSceneSize;
    desc.bufferSize = CaptureRefreshSceneSize;
    desc.outputSize = CaptureRefreshSceneSize;
    desc.renderPath = path;
    desc.realtimeUpdate = true;
    desc.motionBlur = false;
    desc.post.antiAliasing = render::AntiAliasingMethod::None;
    desc.post.ambientOcclusionIntensity = 0.0f;
    desc.post.screenSpaceReflectionIntensity = 0.0f;
    desc.post.exposureMethod = render::AutoExposureMethod::Manual;
    desc.post.applyPhysicalCameraExposure = false;
    switch (frame) {
    case CaptureRefreshFrame::Blended:
        desc.realDeltaTime = BlendFraction * CaptureRefreshSeconds;
        break;
    case CaptureRefreshFrame::HalfFaded:
        desc.realDeltaTime = FadeFraction * CaptureRefreshSeconds;
        break;
    case CaptureRefreshFrame::Refreshed:
    case CaptureRefreshFrame::Shown:
        desc.realDeltaTime = CaptureRefreshSeconds;
        break;
    default:
        break;
    }

    return desc;
}

Mat4d CaptureRefreshTransform(CaptureRefreshObject object, CaptureRefreshFrame frame) noexcept {
    Bounds bounds;
    switch (object) {
    case CaptureRefreshObject::Wall:
        bounds.low = Vec3d(WallDistance, -400.0, -400.0);
        bounds.high = Vec3d(WallDistance + 1.0, 400.0, 400.0);
        break;
    case CaptureRefreshObject::Emitter: {
        const bool moved = frame >= CaptureRefreshFrame::BlendStarted;
        const bool cut = frame >= CaptureRefreshFrame::CutEmitter;
        bounds.low = Vec3d(cut ? -FarPlaneDistance : EmitterFar, moved ? 0.0 : -EmitterWidth,
                           FloorHeight - 1.0);
        bounds.high = Vec3d(EmitterNear, moved ? EmitterWidth : 0.0, FloorHeight);
        break;
    }
    default:
        bounds.low = Vec3d(BackDistance - 1.0, -1500.0, -1500.0);
        bounds.high = Vec3d(BackDistance, 1500.0, 1500.0);
        break;
    }

    const Vec3d scale = (bounds.high - bounds.low) / CubeSide;
    return Mat4d::Scale(scale) * Mat4d::Translation((bounds.low + bounds.high) * 0.5);
}

render::RenderReflectionCaptureDesc CaptureRefreshCapture(CaptureRefreshFrame frame) noexcept {
    render::RenderReflectionCaptureDesc desc;
    desc.influenceRadius = InfluenceRadius;
    desc.runtimeCapture = frame >= CaptureRefreshFrame::FarPlane;
    if (frame == CaptureRefreshFrame::FarPlane) {
        desc.maxViewDistance = FarPlaneDistance;
        desc.finiteFarPlane = true;
    }

    const bool dark =
        frame == CaptureRefreshFrame::SkyScale0 || frame == CaptureRefreshFrame::SkyExcluded;
    const float skyScale = dark                                      ? 0.0f
                           : frame == CaptureRefreshFrame::SkyScale1 ? 1.0f
                           : frame == CaptureRefreshFrame::SkyScale2 ? 2.0f
                                                                     : 0.1f;
    desc.runtimeSkyLightScale = Vec3(skyScale, skyScale, skyScale);
    return desc;
}

void CheckCaptureRefreshScene(const Array<Array<uint8>>& images,
                              const float (&brightness)[CaptureRefreshFrameCount],
                              CaptureRefreshCheck check) noexcept {
    constexpr usize pixels = static_cast<usize>(CaptureRefreshSceneSize.x) *
                             static_cast<usize>(CaptureRefreshSceneSize.y);
    bool sizes = images.Size() == CaptureRefreshFrameCount;
    for (const Array<uint8>& image : images) {
        sizes = sizes && image.Size() == pixels * PixelChannels * sizeof(uint16);
    }

    check(sizes, "scene RC frames read back");
    if (!sizes) {
        return;
    }

    const auto image = [&images](CaptureRefreshFrame frame) noexcept -> const Array<uint8>& {
        return images[static_cast<usize>(frame)];
    };
    // 두 프레임을 t로 섞은 색과 다른 프레임의 최대 차이다.
    const auto difference = [&image](CaptureRefreshFrame got, CaptureRefreshFrame from,
                                     CaptureRefreshFrame to, double t) noexcept {
        double largest = 0.0;
        for (usize pixel = 0; pixel < pixels; ++pixel) {
            for (usize channel = 0; channel < ColorChannels; ++channel) {
                const double expected = ValueAt(image(from), pixel, channel) * (1.0 - t) +
                                        ValueAt(image(to), pixel, channel) * t;
                largest =
                    math::Max(largest, math::Abs(ValueAt(image(got), pixel, channel) - expected));
            }
        }

        return largest;
    };
    double peak = 0.0;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        for (usize channel = 0; channel < ColorChannels; ++channel) {
            peak = math::Max(peak, ValueAt(image(CaptureRefreshFrame::Refreshed), pixel, channel));
        }
    }

    using Frame = CaptureRefreshFrame;
    const double tolerance = peak * Tolerance;
    const double content = difference(Frame::Refreshed, Frame::Loaded, Frame::Loaded, 0.0);
    const double removed = difference(Frame::Removed, Frame::Refreshed, Frame::Refreshed, 0.0);
    printf("    scene RC: peak %.4f, content change %.4f, capture %.4f\n", peak, content, removed);
    check(peak > MinimumPeak && content > peak * MinimumContentChange &&
              removed > peak * MinimumContentChange,
          "scene RC reflects the emitter and its move");

    const double idle = difference(Frame::Idle, Frame::Loaded, Frame::Loaded, 0.0);
    const double started = difference(Frame::BlendStarted, Frame::Loaded, Frame::Loaded, 0.0);
    const double blended = difference(Frame::Blended, Frame::Loaded, Frame::Refreshed,
                                      static_cast<double>(BlendFraction));
    printf("    scene RC blend errors: idle %.5f, start %.5f, quarter %.5f\n", idle, started,
           blended);
    check(idle <= tolerance && started <= tolerance,
          "scene RC keeps the old reflection until a smooth refresh advances");
    check(blended <= tolerance, "scene RC blends the old and the new reflection by the fraction");

    const double fadeStarted = difference(Frame::FadeStarted, Frame::Removed, Frame::Removed, 0.0);
    const double faded = difference(Frame::HalfFaded, Frame::Removed, Frame::Shown,
                                    static_cast<double>(FadeFraction));
    const double shown = difference(Frame::Shown, Frame::Refreshed, Frame::Refreshed, 0.0);
    printf("    scene RC fade errors: start %.5f, half %.5f, full %.5f\n", fadeStarted, faded,
           shown);
    check(fadeStarted <= tolerance && faded <= tolerance && shown <= tolerance,
          "scene RC fades a late reflection capture in");

    const double clipped = difference(Frame::FarPlane, Frame::Shown, Frame::Shown, 0.0);
    const double farPlane = difference(Frame::FarPlane, Frame::CutEmitter, Frame::CutEmitter, 0.0);
    printf("    scene RC far plane: change %.5f, error %.5f\n", clipped, farPlane);
    check(clipped > peak * MinimumFarPlaneChange && farPlane <= tolerance,
          "scene RC clips the capture at the finite far plane");

    // 뒷벽은 sky light만 비춘다. 배율 2의 몫은 배율 1의 두 배다.
    const double skyChange = difference(Frame::SkyScale1, Frame::SkyScale0, Frame::SkyScale0, 0.0);
    const double skyError = difference(Frame::SkyScale1, Frame::SkyScale0, Frame::SkyScale2, 0.5);
    printf("    scene RC sky light scale: change %.5f, error %.5f\n", skyChange, skyError);
    check(skyChange > MinimumSkyChange && skyError <= skyChange * SkyTolerance,
          "scene RC scales the sky light inside the capture");

    // 하늘로 뺀 화소는 반사에 남지 않지만 평균 밝기에는 들어간다(UE는 알파를 곱하기 전에 잰다).
    const double excluded = difference(Frame::SkyExcluded, Frame::SkyScale0, Frame::SkyScale0, 0.0);
    const double leaked =
        difference(Frame::SkyExcluded, Frame::SkyNoCapture, Frame::SkyNoCapture, 0.0);
    const double kept = static_cast<double>(brightness[static_cast<usize>(Frame::SkyScale0)]);
    const double counted = static_cast<double>(brightness[static_cast<usize>(Frame::SkyExcluded)]);
    printf("    scene RC sky exclusion: change %.5f, left %.5f, brightness %.5f, reference %.5f\n",
           excluded, leaked, counted, kept);
    check(excluded > peak * MinimumFarPlaneChange && leaked <= tolerance,
          "scene RC leaves excluded sky pixels out of the reflection");
    check(kept > 0.0 && math::Abs(counted / kept - 1.0) <= BrightnessTolerance,
          "scene RC counts excluded sky pixels in the average brightness");
}

} // namespace sandbox
