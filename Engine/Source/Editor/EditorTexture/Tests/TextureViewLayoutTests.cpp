#include "../Private/TextureViewLayout.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 텍스처를 놓는 자리 셈의 시험이다(Docs/Design/TextureEditor.ko.md 7.4절).
using namespace rocks;

namespace texture_view_layout_tests_file {

using editor::NearestTextureZoomStep;
using editor::TextureViewFit;
using editor::TextureViewLayout;
using editor::TextureZoomMaxStep;
using editor::TextureZoomMinStep;
using editor::TextureZoomOfStep;
using editor::TextureZoomStepsPerOctave;

constexpr double Tolerance = 1.0e-9;

bool Near(double left, double right) noexcept {
    return math::Abs(left - right) <= Tolerance;
}

// viewport 픽셀 아래의 texel 자리다(uv 대응으로 셈한다 — 셰이더가 보는 것과 같다).
Vec2d TexelAt(const TextureViewLayout& layout, Vec2d pixel) noexcept {
    const Vec2d scale = layout.UvScale();
    const Vec2d offset = layout.UvOffset();
    const IntVec2 viewport = layout.ViewportSize();
    const IntVec2 content = layout.ContentSize();
    return Vec2d{(pixel.x / viewport.x * scale.x + offset.x) * content.x,
                 (pixel.y / viewport.y * scale.y + offset.y) * content.y};
}

TextureViewLayout MakeLayout(IntVec2 content, IntVec2 viewport) noexcept {
    TextureViewLayout layout;
    layout.SetContentSize(content);
    layout.SetViewportSize(viewport);
    return layout;
}

TEST(TextureViewLayout_ZoomStepsLandOnPowersOfTwo) {
    double expected = 1.0 / 64.0;
    for (int32 step = TextureZoomMinStep; step <= TextureZoomMaxStep;
         step += TextureZoomStepsPerOctave) {
        CHECK(TextureZoomOfStep(step) == expected);
        expected *= 2.0;
    }

    CHECK(TextureZoomOfStep(TextureZoomMaxStep) == 16.0);
    CHECK(TextureZoomOfStep(TextureZoomMinStep - 1) == TextureZoomOfStep(TextureZoomMinStep));
    CHECK(TextureZoomOfStep(TextureZoomMaxStep + 1) == TextureZoomOfStep(TextureZoomMaxStep));
}

TEST(TextureViewLayout_ZoomStepsGrowEvenlyAndRoundTrip) {
    const double ratio = platform::PlatformMath::Pow(2.0, 1.0 / 16.0);
    for (int32 step = TextureZoomMinStep; step <= TextureZoomMaxStep; ++step) {
        CHECK(NearestTextureZoomStep(TextureZoomOfStep(step)) == step);
        if (step < TextureZoomMaxStep) {
            CHECK(Near(TextureZoomOfStep(step + 1) / TextureZoomOfStep(step), ratio));
        }
    }

    CHECK(NearestTextureZoomStep(0.0) == 0);
    CHECK(NearestTextureZoomStep(-1.0) == 0);
    CHECK(NearestTextureZoomStep(platform::PlatformMath::Infinity<double>()) == 0);
    CHECK(NearestTextureZoomStep(1.0e9) == TextureZoomMaxStep);
    CHECK(NearestTextureZoomStep(1.0e-9) == TextureZoomMinStep);
}

// 툴바 막대는 로그 눈금이고, 단계마다 제자리로 돌아온다.
TEST(TextureViewLayout_SliderIsLogarithmic) {
    CHECK(editor::TextureZoomSliderOf(TextureZoomOfStep(TextureZoomMinStep)) == 0.0f);
    CHECK(editor::TextureZoomSliderOf(TextureZoomOfStep(TextureZoomMaxStep)) == 1.0f);
    CHECK(Near(editor::TextureZoomSliderOf(1.0), 0.6f));
    CHECK(editor::TextureZoomSliderOf(0.0) == editor::TextureZoomSliderOf(1.0));
    for (int32 step = TextureZoomMinStep; step <= TextureZoomMaxStep; ++step) {
        CHECK(editor::TextureZoomStepOfSlider(
                  editor::TextureZoomSliderOf(TextureZoomOfStep(step))) == step);
    }

    CHECK(editor::TextureZoomStepOfSlider(-1.0f) == TextureZoomMinStep);
    CHECK(editor::TextureZoomStepOfSlider(2.0f) == TextureZoomMaxStep);
}

TEST(TextureViewLayout_FitShrinksButNeverMagnifies) {
    TextureViewLayout layout = MakeLayout({1024, 512}, {512, 512});
    CHECK(layout.Fit() == TextureViewFit::ScaleToFit);
    CHECK(layout.Zoom() == 0.5);
    CHECK(layout.Origin().x == 0.0);
    CHECK(layout.Origin().y == 128.0);

    layout.SetContentSize({64, 32});
    CHECK(layout.Zoom() == 1.0);
    CHECK(layout.Origin().x == 224.0);
    CHECK(layout.Origin().y == 240.0);
}

TEST(TextureViewLayout_FillMagnifiesAndKeepsAspect) {
    TextureViewLayout layout = MakeLayout({64, 32}, {512, 512});
    layout.SetFit(TextureViewFit::ScaleToFill);
    CHECK(layout.Zoom() == 8.0);
    CHECK(layout.DrawnSize().x == 512.0);
    CHECK(layout.DrawnSize().y == 256.0);

    layout.SetContentSize({2048, 1024});
    CHECK(layout.Zoom() == 0.25);
}

TEST(TextureViewLayout_FittedZoomFollowsViewport) {
    TextureViewLayout layout = MakeLayout({1024, 1024}, {512, 512});
    layout.SetViewportSize({256, 512});
    CHECK(layout.Zoom() == 0.25);

    // Custom은 viewport가 바뀌어도 배율을 지킨다.
    layout.SetFit(TextureViewFit::Custom);
    layout.SetViewportSize({700, 700});
    CHECK(layout.Zoom() == 0.25);
}

TEST(TextureViewLayout_WheelKeepsTexelUnderPointer) {
    TextureViewLayout layout = MakeLayout({4096, 4096}, {800, 600});
    layout.SetZoomStep(-TextureZoomStepsPerOctave);
    const Vec2d pointer{137.0, 451.0};
    const Vec2d texel = TexelAt(layout, pointer);
    for (int32 index = 0; index < 4; ++index) {
        layout.ZoomBy(1, pointer);
        const Vec2d now = TexelAt(layout, pointer);
        CHECK(math::Abs(now.x - texel.x) < 1.0e-6);
        CHECK(math::Abs(now.y - texel.y) < 1.0e-6);
    }

    // 배율이 1 이상이면 픽셀 맞춤이 자리를 반 픽셀까지 옮긴다.
    for (int32 index = 0; index < 12; ++index) {
        layout.ZoomBy(1, pointer);
        const Vec2d now = TexelAt(layout, pointer);
        const double tolerance = layout.Zoom() < 1.0 ? 1.0e-6 : 0.5 / layout.Zoom() + 1.0e-6;
        CHECK(math::Abs(now.x - texel.x) <= tolerance);
        CHECK(math::Abs(now.y - texel.y) <= tolerance);
    }
}

TEST(TextureViewLayout_WheelFromFitStartsAtNearestStep) {
    TextureViewLayout layout = MakeLayout({1000, 1000}, {600, 600});
    CHECK(Near(layout.Zoom(), 0.6));
    const int32 nearest = NearestTextureZoomStep(0.6);
    layout.ZoomBy(1, Vec2d{300.0, 300.0});
    CHECK(layout.Fit() == TextureViewFit::Custom);
    CHECK(layout.ZoomStep() == nearest + 1);
    CHECK(layout.Zoom() > 0.6);

    layout.SetFit(TextureViewFit::ScaleToFit);
    layout.ZoomBy(-1, Vec2d{300.0, 300.0});
    CHECK(layout.ZoomStep() == nearest - 1);
    CHECK(layout.Zoom() < 0.6);
}

TEST(TextureViewLayout_ZoomStopsAtLimits) {
    TextureViewLayout layout = MakeLayout({256, 256}, {512, 512});
    layout.ZoomBy(1000000000, Vec2d{});
    CHECK(layout.Zoom() == 16.0);
    layout.ZoomBy(-2000000000, Vec2d{});
    CHECK(layout.Zoom() == 1.0 / 64.0);
}

TEST(TextureViewLayout_PanStopsAtTextureEdges) {
    TextureViewLayout layout = MakeLayout({1000, 100}, {400, 400});
    layout.SetZoomStep(0);
    // 작은 축은 가운데에 남는다.
    CHECK(layout.Pan(Vec2d{10.0, 50.0}));
    CHECK(layout.Origin().x == -290.0);
    CHECK(layout.Origin().y == 150.0);

    CHECK(layout.Pan(Vec2d{100000.0, 0.0}));
    CHECK(layout.Origin().x == 0.0);
    CHECK(!layout.Pan(Vec2d{1.0, 1.0}));
    CHECK(layout.Pan(Vec2d{-100000.0, 0.0}));
    CHECK(layout.Origin().x == -600.0);
    CHECK(!layout.Pan(Vec2d{platform::PlatformMath::Infinity<double>(), 0.0}));
    CHECK(layout.Origin().x == -600.0);
}

TEST(TextureViewLayout_ShrinkingRecentersAndResizeReclamps) {
    TextureViewLayout layout = MakeLayout({1000, 1000}, {400, 400});
    layout.SetZoomStep(0);
    (void)layout.Pan(Vec2d{-300.0, 0.0});
    CHECK(layout.Origin().x == -600.0);

    // viewport가 커지면 끝이 안으로 들어오지 않게 따라간다.
    layout.SetViewportSize({800, 800});
    CHECK(layout.Origin().x == -200.0);

    // 다 들어올 만큼 줄이면 가운데다.
    layout.SetZoomStep(-TextureZoomStepsPerOctave);
    CHECK(layout.Origin().x == 150.0);
    CHECK(layout.Origin().y == 150.0);
}

TEST(TextureViewLayout_SnapsToPixelsWhenMagnified) {
    // 홀수 차이라 가운데가 반 픽셀이다.
    TextureViewLayout layout = MakeLayout({3, 3}, {400, 401});
    layout.SetZoomStep(0);
    CHECK(layout.Origin().x == math::Round(layout.Origin().x));
    CHECK(layout.Origin().y == 199.0);
    CHECK(math::Abs(layout.Origin().x - 198.5) == 0.5);

    layout.SetZoomStep(-TextureZoomStepsPerOctave);
    CHECK(layout.Origin().x == 199.25);
}

TEST(TextureViewLayout_AutomaticLodFollowsMinification) {
    TextureViewLayout layout = MakeLayout({4096, 4096}, {512, 512});
    CHECK(layout.AutomaticLod() == 3.0f);
    layout.SetZoomStep(-TextureZoomStepsPerOctave);
    CHECK(layout.AutomaticLod() == 1.0f);
    layout.SetZoomStep(0);
    CHECK(layout.AutomaticLod() == 0.0f);
    layout.SetZoomStep(TextureZoomMaxStep);
    CHECK(layout.AutomaticLod() == 0.0f);
}

TEST(TextureViewLayout_EmptySizesKeepIdentityMapping) {
    TextureViewLayout layout;
    CHECK(!layout.IsVisible());
    CHECK(layout.Zoom() == 1.0);
    CHECK(layout.UvScale().x == 1.0);
    CHECK(layout.UvOffset().x == 0.0);

    layout.SetContentSize({-4, 16});
    layout.SetViewportSize({100, 100});
    CHECK(!layout.IsVisible());
    CHECK(layout.UvScale().y == 1.0);
}

// 맞춤은 경계선이 설 자리를 둘레에 남긴다. 고른 배율에는 듣지 않는다.
TEST(TextureViewLayout_FitMarginKeepsBorderInside) {
    editor::TextureViewLayout layout;
    layout.SetViewportSize(IntVec2{102, 52});
    layout.SetContentSize(IntVec2{100, 100});
    layout.SetFitMargin(1);
    CHECK(layout.Zoom() == 0.5);
    CHECK(layout.Origin().y == 1.0);
    layout.SetFit(editor::TextureViewFit::ScaleToFill);
    layout.SetContentSize(IntVec2{50, 25});
    CHECK(layout.Zoom() == 2.0);
    CHECK(layout.Origin().x == 1.0 && layout.Origin().y == 1.0);
    layout.SetZoomStep(0);
    CHECK(layout.Zoom() == 1.0);

    // 여백이 viewport보다 넓어도 배율은 양수다.
    layout.SetFit(editor::TextureViewFit::ScaleToFit);
    layout.SetFitMargin(1000);
    CHECK(layout.Zoom() > 0.0);
    layout.SetFitMargin(-5);
    CHECK(layout.Zoom() == 1.0);
}

} // namespace texture_view_layout_tests_file
