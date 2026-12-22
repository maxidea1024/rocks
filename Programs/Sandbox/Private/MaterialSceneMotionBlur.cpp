#include "MaterialSceneMotionBlur.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;

constexpr double BoxDistance = 250.0;
// 앞면 거리에서 프레임마다 8 픽셀이다(가로 화각 90도 — 250 cm에서 96 픽셀).
constexpr double BoxStep = 8.0 * BoxDistance / (MotionBlurSceneSize.x * 0.5);
// 옆 가장자리에서 이만큼 안쪽·바깥쪽 픽셀을 읽는다. 흐림은 ±4 픽셀이다.
constexpr double EdgeOffset = 1.5;
constexpr int32 Tolerance = 3;
constexpr double LuminanceWeights[3] = {0.2126390059, 0.7151686788, 0.0721923154};
// motion blur 가시화의 바탕 색(격자를 끄면 0.45 × 0.5·0.2)이다.
constexpr int32 PlainTint = 57;
constexpr int32 WrittenBlue = 23;

struct Pixel {
    int32 channel[3] = {};
};

Pixel PixelAt(const Array<uint8>& image, double x, double y) noexcept {
    const usize column = static_cast<usize>(math::Floor(x));
    const usize row = static_cast<usize>(math::Floor(y));
    const uint8* bytes =
        image.Data() + (row * static_cast<usize>(MotionBlurSceneSize.x) + column) * 4;
    return Pixel{{bytes[0], bytes[1], bytes[2]}};
}

bool Near(const Pixel& pixel, int32 red, int32 green, int32 blue) noexcept {
    return math::Abs(pixel.channel[0] - red) <= Tolerance &&
           math::Abs(pixel.channel[1] - green) <= Tolerance &&
           math::Abs(pixel.channel[2] - blue) <= Tolerance;
}

// 앞면 중심에서 (across, up) cm 떨어진 점의 픽셀 자리다.
Vec2d PixelOf(double across, double up) noexcept {
    const Vec3d front = MotionBlurSceneBoxFront(MotionBlurSceneFrames - 1);
    const double half = MotionBlurSceneSize.x * 0.5;
    return Vec2d(half + (front.y + across) / front.x * half,
                 MotionBlurSceneSize.y * 0.5 - (front.z + up) / front.x * half);
}

double Sum(const Pixel& pixel) noexcept {
    return static_cast<double>(pixel.channel[0] + pixel.channel[1] + pixel.channel[2]);
}

void CheckBlur(const char* name, const Array<uint8>& off, const Array<uint8>& blur, uint32 samples,
               MotionBlurSceneCheck check) noexcept {
    const Vec2d center = PixelOf(0.0, 0.0);
    const double level = Sum(PixelAt(off, center.x, center.y));
    char what[160];
    snprintf(what, sizeof(what), "scene MB %s (%u samples) keeps the middle of the box", name,
             samples);
    check(level > 60.0 &&
              math::Abs(Sum(PixelAt(blur, center.x, center.y)) - level) <= 3.0 * Tolerance,
          what);
    const double sides[2] = {-1.0, 1.0};
    for (const double side : sides) {
        const Vec2d edge = PixelOf(side * MotionBlurSceneBoxHalf, 0.0);
        const double insideX = edge.x - side * EdgeOffset;
        const double outsideX = edge.x + side * EdgeOffset;
        const double inside = Sum(PixelAt(blur, insideX, edge.y));
        const double outside = Sum(PixelAt(blur, outsideX, edge.y));
        const bool sharp = Sum(PixelAt(off, insideX, edge.y)) >= level - 3.0 * Tolerance &&
                           Sum(PixelAt(off, outsideX, edge.y)) <= 3.0 * Tolerance;
        printf("    scene MB %s (%u samples) %s edge: inside %.0f outside %.0f of %.0f\n", name,
               samples, side < 0.0 ? "trailing" : "leading", inside, outside, level);
        snprintf(what, sizeof(what), "scene MB %s (%u samples) blurs the %s edge of the box", name,
                 samples, side < 0.0 ? "trailing" : "leading");
        check(sharp && inside < 0.97 * level && inside > outside && outside > 0.05 * level, what);
    }

    // 움직임과 나란한 가장자리는 그대로다.
    const Vec2d top = PixelOf(0.0, MotionBlurSceneBoxHalf);
    snprintf(what, sizeof(what), "scene MB %s (%u samples) keeps the top edge of the box", name,
             samples);
    check(Sum(PixelAt(blur, top.x, top.y + EdgeOffset)) >= level - 6.0 * Tolerance &&
              Sum(PixelAt(blur, top.x, top.y - EdgeOffset)) <= 6.0 * Tolerance,
          what);
}

} // namespace

Vec3d MotionBlurSceneBoxFront(uint32 step) noexcept {
    // 마지막 프레임에 화면 가운데다.
    const double remaining = static_cast<double>(MotionBlurSceneFrames - 1 - step);
    return Vec3d(BoxDistance, -remaining * BoxStep, 0.0);
}

render::ViewDesc MakeMotionBlurSceneView(MotionBlurSceneView kind) noexcept {
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{static_cast<uint32>(kind), 1}};
    view.renderSize = MotionBlurSceneSize;
    view.bufferSize = MotionBlurSceneSize;
    view.renderPath = kind == MotionBlurSceneView::ForwardBlur ? render::RenderPath::ForwardPlus
                                                               : render::RenderPath::Deferred;
    view.realtimeUpdate = true;
    view.motionBlur = kind != MotionBlurSceneView::Off;
    view.visualizeMotionBlur = kind == MotionBlurSceneView::VisualizeMotionBlur;
    view.visualizeReprojection = kind == MotionBlurSceneView::VisualizeReprojection;
    view.motionBlurSettings.visualizeDebugInformation = false;
    view.post.motionBlur.amount = 1.0f;
    view.post.motionBlur.max = 100.0f;
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    view.post.ambientOcclusionIntensity = 0.0f;
    view.post.screenSpaceReflectionIntensity = 0.0f;
    view.post.exposureMethod = render::AutoExposureMethod::Manual;
    view.post.applyPhysicalCameraExposure = false;
    view.post.quantizationDither = false;
    view.post.vignetteIntensity = 0.0f;
    view.post.bloomIntensity = 0.0f;
    if (view.visualizeReprojection) {
        // 흐린 색이 아니라 상자의 색 그대로를 겹친다.
        view.motionBlur = false;
    }

    return view;
}

void CheckMotionBlurScene(const Array<uint8> (&images)[MotionBlurSceneViewCount], uint32 samples,
                          MotionBlurSceneCheck check) noexcept {
    const usize bytes =
        static_cast<usize>(MotionBlurSceneSize.x) * static_cast<usize>(MotionBlurSceneSize.y) * 4;
    bool ready = true;
    for (const Array<uint8>& image : images) {
        ready &= image.Size() == bytes;
    }

    check(ready, "scene MB views read back");
    if (!ready) {
        return;
    }

    const auto at = [&images](MotionBlurSceneView kind) noexcept -> const Array<uint8>& {
        return images[static_cast<uint32>(kind)];
    };
    const Array<uint8>& off = at(MotionBlurSceneView::Off);
    CheckBlur("Deferred", off, at(MotionBlurSceneView::Blur), samples, check);
    CheckBlur("Forward+", off, at(MotionBlurSceneView::ForwardBlur), samples, check);

    // 가시화: 상자는 velocity pass가 쓴 노랑 기운, 멈춘 카메라의 하늘은 회색이다. 두 자리 모두
    // 화살표(타일 가운데)에서 멀다.
    const Vec2d center = PixelOf(0.0, 0.0);
    const Array<uint8>& arrows = at(MotionBlurSceneView::VisualizeMotionBlur);
    check(Near(PixelAt(arrows, center.x, center.y), PlainTint, PlainTint, WrittenBlue),
          "scene MB motion blur view tints the moving box");
    check(Near(PixelAt(arrows, 2.5, 48.5), PlainTint, PlainTint, PlainTint),
          "scene MB motion blur view tints the sky as camera motion");

    // 재투영: 상자 안쪽은 이전 색이 꼭 겹쳐 휘도 그대로다. velocity가 틀리거나 이전 프레임 색이
    // 이어지지 않으면 한쪽 가장자리가 검은 하늘과 섞인다.
    const Pixel box = PixelAt(off, center.x, center.y);
    double luminance = 0.0;
    for (uint32 channel = 0; channel < 3; ++channel) {
        luminance += box.channel[channel] * LuminanceWeights[channel];
    }

    const int32 expected = math::RoundToInt32(static_cast<float>(luminance));
    const Array<uint8>& reprojection = at(MotionBlurSceneView::VisualizeReprojection);
    const double inner = MotionBlurSceneBoxHalf * 0.85;
    const double places[3] = {-inner, 0.0, inner};
    bool overlaps = true;
    for (const double place : places) {
        const Vec2d pixel = PixelOf(place, 0.0);
        const Pixel got = PixelAt(reprojection, pixel.x, pixel.y);
        if (!Near(got, expected, expected, expected)) {
            printf("    scene MB reprojection at %.1f: %d %d %d, expected %d\n", place,
                   got.channel[0], got.channel[1], got.channel[2], expected);
            overlaps = false;
        }
    }

    check(overlaps, "scene MB reprojection view overlaps the previous box with the current one");
}

} // namespace sandbox
