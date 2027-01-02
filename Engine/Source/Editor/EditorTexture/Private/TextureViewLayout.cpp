#include "TextureViewLayout.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 텍스처를 놓는 자리 셈이다(Docs/Design/TextureEditor.ko.md 7.3절).
namespace rocks::editor {

namespace {

// 100% 배율이다.
constexpr double TextureZoomIdentity = 1.0;
constexpr double HalfOf = 0.5;

// 옥타브 안 단계의 배율(2^(n/16))이다.
constexpr double TextureZoomFractions[TextureZoomStepsPerOctave] = {
    1.0,
    1.0442737824274138403,
    1.0905077326652576592,
    1.1387886347566916537,
    1.1892071150027210667,
    1.2418578120734840486,
    1.2968395546510096659,
    1.3542555469368927283,
    1.4142135623730950488,
    1.4768261459394993114,
    1.5422108254079408236,
    1.6104903319492543082,
    1.6817928305074290861,
    1.7562521603732994831,
    1.8340080864093424635,
    1.9152065613971472939,
};

double AxisLimit(double drawn, double viewport) noexcept {
    return drawn > viewport ? (drawn - viewport) * HalfOf : 0.0;
}

} // namespace

double TextureZoomOfStep(int32 step) noexcept {
    // 가장 작은 단계에서부터 세면 나머지가 음수가 되지 않는다.
    const int32 fromMin =
        math::Clamp(step, TextureZoomMinStep, TextureZoomMaxStep) - TextureZoomMinStep;
    const int32 octave = fromMin / TextureZoomStepsPerOctave;
    // 2의 거듭제곱은 정수 나눗셈·곱셈으로 만들어 정확하다.
    constexpr int32 MinOctave = -TextureZoomMinStep / TextureZoomStepsPerOctave;
    const double power = static_cast<double>(1 << octave) / static_cast<double>(1 << MinOctave);
    return TextureZoomFractions[fromMin % TextureZoomStepsPerOctave] * power;
}

int32 NearestTextureZoomStep(double zoom) noexcept {
    if (!math::IsFinite(zoom) || zoom <= 0.0) {
        return 0;
    }

    const double step = math::Clamp(
        platform::PlatformMath::Log2(zoom) * static_cast<double>(TextureZoomStepsPerOctave),
        static_cast<double>(TextureZoomMinStep), static_cast<double>(TextureZoomMaxStep));
    return math::RoundToInt32(step);
}

float TextureZoomSliderOf(double zoom) noexcept {
    const double shown = math::IsFinite(zoom) && zoom > 0.0 ? zoom : TextureZoomIdentity;
    const double step =
        platform::PlatformMath::Log2(shown) * static_cast<double>(TextureZoomStepsPerOctave);
    constexpr double Range = static_cast<double>(TextureZoomMaxStep - TextureZoomMinStep);
    return static_cast<float>(
        math::Clamp((step - static_cast<double>(TextureZoomMinStep)) / Range, 0.0, 1.0));
}

int32 TextureZoomStepOfSlider(float value) noexcept {
    const float ratio = math::IsFinite(value) ? math::Clamp(value, 0.0f, 1.0f) : 0.0f;
    constexpr float Range = static_cast<float>(TextureZoomMaxStep - TextureZoomMinStep);
    return TextureZoomMinStep + math::RoundToInt32(ratio * Range);
}

void TextureViewLayout::SetViewportSize(IntVec2 size) noexcept {
    viewport_ = IntVec2{math::Max(size.x, 0), math::Max(size.y, 0)};
    ClampOffset();
}

void TextureViewLayout::SetContentSize(IntVec2 size) noexcept {
    content_ = IntVec2{math::Max(size.x, 0), math::Max(size.y, 0)};
    ClampOffset();
}

void TextureViewLayout::SetFitMargin(int32 margin) noexcept {
    fitMargin_ = math::Max(margin, 0);
    ClampOffset();
}

void TextureViewLayout::SetFit(TextureViewFit fit) noexcept {
    if (fit == fit_) {
        return;
    }

    if (fit == TextureViewFit::Custom) {
        SetZoomStep(NearestTextureZoomStep(Zoom()));
        return;
    }

    fit_ = fit;
    offset_ = Vec2d{};
}

void TextureViewLayout::SetZoomStep(int32 step) noexcept {
    ApplyStep(step, Vec2d{static_cast<double>(viewport_.x) * HalfOf,
                          static_cast<double>(viewport_.y) * HalfOf});
}

void TextureViewLayout::ZoomBy(int32 steps, Vec2d anchor) noexcept {
    // 더하기 전에 잘라 큰 steps가 넘치지 않는다.
    constexpr int32 Range = TextureZoomMaxStep - TextureZoomMinStep;
    ApplyStep(NearestTextureZoomStep(Zoom()) + math::Clamp(steps, -Range, Range), anchor);
}

bool TextureViewLayout::Pan(Vec2d delta) noexcept {
    if (!math::IsFinite(delta.x) || !math::IsFinite(delta.y)) {
        return false;
    }

    const Vec2d before = offset_;
    offset_ = Vec2d{offset_.x + delta.x, offset_.y + delta.y};
    ClampOffset();
    return offset_.x != before.x || offset_.y != before.y;
}

bool TextureViewLayout::IsVisible() const noexcept {
    return viewport_.x > 0 && viewport_.y > 0 && content_.x > 0 && content_.y > 0;
}

double TextureViewLayout::Zoom() const noexcept {
    switch (fit_) {
    case TextureViewFit::ScaleToFit:
        return FittedZoom(true);
    case TextureViewFit::ScaleToFill:
        return FittedZoom(false);
    case TextureViewFit::Custom:
        break;
    }

    return TextureZoomOfStep(step_);
}

Vec2d TextureViewLayout::Origin() const noexcept {
    const Vec2d raw = RawOrigin();
    if (Zoom() < TextureZoomIdentity) {
        return raw;
    }

    return Vec2d{math::Round(raw.x), math::Round(raw.y)};
}

Vec2d TextureViewLayout::DrawnSize() const noexcept {
    const double zoom = Zoom();
    return Vec2d{static_cast<double>(content_.x) * zoom, static_cast<double>(content_.y) * zoom};
}

Vec2d TextureViewLayout::UvScale() const noexcept {
    if (!IsVisible()) {
        return Vec2d{1.0, 1.0};
    }

    const Vec2d drawn = DrawnSize();
    return Vec2d{static_cast<double>(viewport_.x) / drawn.x,
                 static_cast<double>(viewport_.y) / drawn.y};
}

Vec2d TextureViewLayout::UvOffset() const noexcept {
    if (!IsVisible()) {
        return Vec2d{};
    }

    const Vec2d drawn = DrawnSize();
    const Vec2d origin = Origin();
    return Vec2d{-origin.x / drawn.x, -origin.y / drawn.y};
}

float TextureViewLayout::AutomaticLod() const noexcept {
    return static_cast<float>(math::Max(0.0, -platform::PlatformMath::Log2(Zoom())));
}

double TextureViewLayout::FittedZoom(bool shrinkOnly) const noexcept {
    if (!IsVisible()) {
        return TextureZoomIdentity;
    }

    // 여백보다 좁은 viewport도 한 픽셀은 쓴다.
    const auto available = [this](int32 size) noexcept {
        return static_cast<double>(
            math::Max(static_cast<int64>(size) - 2 * static_cast<int64>(fitMargin_), int64{1}));
    };
    const double fitted = math::Min(available(viewport_.x) / static_cast<double>(content_.x),
                                    available(viewport_.y) / static_cast<double>(content_.y));
    return shrinkOnly ? math::Min(fitted, TextureZoomIdentity) : fitted;
}

Vec2d TextureViewLayout::RawOrigin() const noexcept {
    const Vec2d drawn = DrawnSize();
    return Vec2d{(static_cast<double>(viewport_.x) - drawn.x) * HalfOf + offset_.x,
                 (static_cast<double>(viewport_.y) - drawn.y) * HalfOf + offset_.y};
}

void TextureViewLayout::ApplyStep(int32 step, Vec2d anchor) noexcept {
    const double before = Zoom();
    const Vec2d origin = RawOrigin();
    step_ = math::Clamp(step, TextureZoomMinStep, TextureZoomMaxStep);
    fit_ = TextureViewFit::Custom;
    offset_ = Vec2d{};
    const double ratio = Zoom() / before;
    const Vec2d centered = RawOrigin();
    // anchor 아래 texel이 새 배율에서도 anchor에 오는 왼쪽 위 — 가운데 놓은 왼쪽 위와의 차이가
    // 벗어난 만큼이다.
    offset_ = Vec2d{anchor.x - (anchor.x - origin.x) * ratio - centered.x,
                    anchor.y - (anchor.y - origin.y) * ratio - centered.y};
    ClampOffset();
}

void TextureViewLayout::ClampOffset() noexcept {
    const Vec2d drawn = DrawnSize();
    const double limitX = AxisLimit(drawn.x, static_cast<double>(viewport_.x));
    const double limitY = AxisLimit(drawn.y, static_cast<double>(viewport_.y));
    offset_ =
        Vec2d{math::Clamp(offset_.x, -limitX, limitX), math::Clamp(offset_.y, -limitY, limitY)};
}

} // namespace rocks::editor
