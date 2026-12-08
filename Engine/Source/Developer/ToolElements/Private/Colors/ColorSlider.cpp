#include <Core/Math/MathUtility.h>
#include <UiCore/Checkerboard.h>
#include <UiCore/UiHostServices.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <ToolElements/Colors/ColorSlider.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

namespace {

// 숫자 칸 최대 기본값(UE FLT_MAX — 실질적으로 제한 없음)과 단계 기본값(UE Delta 0.01)이다.
constexpr double ColorSliderSpinMaximumDefault = 3.402823466e38;
constexpr double ColorSliderDeltaDefault = 0.01;

} // namespace

ColorSlider::ColorSlider(Allocator& allocator, SharedPtr<TextShaper> shaper,
                         Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      style_(DefaultColorPickerStyle()), gradient_(allocator),
      spinMax_(ColorSliderSpinMaximumDefault), delta_(ColorSliderDeltaDefault) {
    (void)gradient_.TryPushBack(LinearColor::Black());
    (void)gradient_.TryPushBack(LinearColor::White());
}

ColorSlider::~ColorSlider() noexcept = default;

Result<void> ColorSlider::Initialize(float fontSize, ColorSliderOrientation orientation) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    orientation_ = orientation;
    if (orientation == ColorSliderOrientation::Horizontal) {
        auto made = SharedPtr<SpinBox>::TryMake(allocator_, allocator_, shaper_, platform_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        SpinBox& spin = *made.Value();
        auto ready = spin.Initialize(fontSize);
        if (ready) {
            ready = spin.SetValueRange(spinMin_, spinMax_);
        }

        if (ready) {
            ready = spin.SetSliderRange(sliderMin_, sliderMax_);
        }

        if (ready) {
            ready = spin.SetDelta(delta_);
        }

        if (ready) {
            ready = spin.SetFractionalDigits(ColorSliderMinFractionalDigits,
                                             ColorSliderMaxFractionalDigits);
        }

        if (ready) {
            ready = spin.SetValue(value_);
        }

        if (ready) {
            ready = TryAddChild(made.Value());
        }

        if (!ready) {
            return ready;
        }

        spin.SetSpinBoxStyle(style_.sliderSpinBox);
        spin.SetDynamicSliderRange(dynamicMaximum_, false);
        spin.SetOnChanged(Delegate<void(double)>::CreateLambda([this](double value) noexcept {
            value_ = value;
            GrowSliderMaximum(value);
            InvalidatePaint();
            changed_.ExecuteIfBound(value);
        }));
        spin.SetOnDynamicSliderRangeChanged(
            Delegate<void(double, bool)>::CreateLambda([this](double bound, bool maximum) noexcept {
                if (maximum) {
                    sliderMax_ = bound;
                    InvalidatePaint();
                }
            }));
        spin.SetOnDragBegin(
            Delegate<void()>::CreateLambda([this]() noexcept { spinBegin_.ExecuteIfBound(); }));
        spin.SetOnDragEnd(Delegate<void(double)>::CreateLambda(
            [this](double value) noexcept { spinEnd_.ExecuteIfBound(value); }));
        spin_ = Move(made.Value());
    }

    initialized_ = true;
    InvalidateLayout();
    return Result<void>::Success();
}

Result<void> ColorSlider::SetLabel(const SharedPtr<Element>& label) noexcept {
    if (label_) {
        (void)RemoveChild(*label_);
        label_.Reset();
    }

    if (label && orientation_ == ColorSliderOrientation::Horizontal) {
        auto added = TryAddChild(label);
        if (!added) {
            return added;
        }

        label_ = label;
    }

    InvalidateLayout();
    return Result<void>::Success();
}

Result<void> ColorSlider::SetValue(double value) noexcept {
    if (!math::IsFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ApplyValue(value, false);
    return Result<void>::Success();
}

double ColorSlider::Value() const noexcept {
    return value_;
}

Result<void> ColorSlider::SetSliderRange(double minimum, double maximum) noexcept {
    if (!math::IsFinite(minimum) || !math::IsFinite(maximum) || !(minimum < maximum)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (spin_) {
        auto set = spin_->SetSliderRange(minimum, maximum);
        if (!set) {
            return set;
        }
    }

    sliderMin_ = minimum;
    sliderMax_ = maximum;
    GrowSliderMaximum(value_);
    InvalidatePaint();
    return Result<void>::Success();
}

Result<void> ColorSlider::SetSpinRange(double minimum, double maximum) noexcept {
    if (!math::IsFinite(minimum) || !math::IsFinite(maximum) || !(minimum < maximum)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (spin_) {
        auto set = spin_->SetValueRange(minimum, maximum);
        if (!set) {
            return set;
        }
    }

    spinMin_ = minimum;
    spinMax_ = maximum;
    ApplyValue(value_, false);
    return Result<void>::Success();
}

double ColorSlider::SliderMaximum() const noexcept {
    return sliderMax_;
}

Result<void> ColorSlider::SetDelta(double delta) noexcept {
    if (!math::IsFinite(delta) || delta < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (spin_) {
        auto set = spin_->SetDelta(delta);
        if (!set) {
            return set;
        }
    }

    delta_ = delta;
    return Result<void>::Success();
}

void ColorSlider::SetDynamicMaximum(bool enabled) noexcept {
    dynamicMaximum_ = enabled;
    if (spin_) {
        spin_->SetDynamicSliderRange(enabled, false);
    }
}

Result<void> ColorSlider::SetGradient(Span<const LinearColor> colors) noexcept {
    if (colors.Size() < 2) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const LinearColor& color : colors) {
        if (!color.IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Array<LinearColor> copy(allocator_);
    if (!copy.TryResize(colors.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize i = 0; i < colors.Size(); ++i) {
        copy[i] = colors[i];
    }

    gradient_ = Move(copy);
    InvalidatePaint();
    return Result<void>::Success();
}

void ColorSlider::SetAlphaBackground(bool enabled) noexcept {
    alphaBackground_ = enabled;
    InvalidatePaint();
}

void ColorSlider::SetUseSrgb(bool useSrgb) noexcept {
    useSrgb_ = useSrgb;
    InvalidatePaint();
}

void ColorSlider::SetColorPickerStyle(const ColorPickerStyle& style) noexcept {
    styleExplicit_ = true;
    style_ = style;
    if (spin_) {
        spin_->SetSpinBoxStyle(style.sliderSpinBox);
    }

    // 막대 자리(레이블 간격)도 이 스타일이다.
    InvalidateLayout();
    InvalidatePaint();
}

void ColorSlider::ApplyStyles(const UiHostServices& host) noexcept {
    if (styleExplicit_) {
        return;
    }

    const ColorPickerStyle* style = host.FindStyle<ColorPickerStyle>(ColorPickerStyleName);
    const ColorPickerStyle& next = style ? *style : DefaultColorPickerStyle();
    if (!(next == style_)) {
        style_ = next;
        if (spin_) {
            spin_->SetSpinBoxStyle(style_.sliderSpinBox);
        }

        InvalidateLayout();
        InvalidatePaint();
    }
}

void ColorSlider::SetOnValueChanged(Delegate<void(double)>&& callback) noexcept {
    changed_ = Move(callback);
}

void ColorSlider::SetOnBarDragBegin(Delegate<void()>&& callback) noexcept {
    barBegin_ = Move(callback);
}

void ColorSlider::SetOnBarDragEnd(Delegate<void(double)>&& callback) noexcept {
    barEnd_ = Move(callback);
}

void ColorSlider::SetOnSpinDragBegin(Delegate<void()>&& callback) noexcept {
    spinBegin_ = Move(callback);
}

void ColorSlider::SetOnSpinDragEnd(Delegate<void(double)>&& callback) noexcept {
    spinEnd_ = Move(callback);
}

SpinBox* ColorSlider::Spin() const noexcept {
    return spin_.Get();
}

bool ColorSlider::IsDragging() const noexcept {
    return dragging_;
}

Box2<float> ColorSlider::BarBounds() const noexcept {
    const Vec2 size = GetGeometry().size;
    if (orientation_ == ColorSliderOrientation::Vertical) {
        return {{0, 0}, size};
    }

    const float left = ColorSliderLabelWidth + style_.sliderLabelGap;
    const float right = math::Max(left, size.x - style_.sliderLabelGap - ColorSliderSpinWidth);
    return {{left, 0}, {right, size.y}};
}

float ColorSlider::Fraction() const noexcept {
    const double span = sliderMax_ - sliderMin_;
    if (!(span > 0)) {
        return 0.0f;
    }

    return static_cast<float>(math::Clamp((value_ - sliderMin_) / span, 0.0, 1.0));
}

Box2<float> ColorSlider::SelectorBounds() const noexcept {
    const Box2<float> bar = BarBounds();
    const Vec2 size = bar.max - bar.min;
    const float fraction = Fraction();
    if (orientation_ == ColorSliderOrientation::Vertical) {
        // 1이 위다(UE — 위치 범위는 길이 − 두께).
        const float top =
            (1.0f - fraction) * math::Max(0.0f, size.y - ColorSliderSelectorThickness);
        return {
            {bar.min.x + ColorSliderSelectorInset, bar.min.y + top},
            {bar.max.x - ColorSliderSelectorInset, bar.min.y + top + ColorSliderSelectorThickness}};
    }

    const float left = fraction * math::Max(0.0f, size.x - ColorSliderSelectorThickness);
    return {
        {bar.min.x + left, bar.min.y + ColorSliderSelectorInset},
        {bar.min.x + left + ColorSliderSelectorThickness, bar.max.y - ColorSliderSelectorInset}};
}

double ColorSlider::ValueAt(Vec2 local) const noexcept {
    const Box2<float> bar = BarBounds();
    const Vec2 size = bar.max - bar.min;
    const float half = ColorSliderSelectorThickness * 0.5f;
    float fraction = 0.0f;
    if (orientation_ == ColorSliderOrientation::Vertical) {
        const float range = size.y - ColorSliderSelectorThickness;
        fraction =
            range > 0 ? 1.0f - math::Clamp((local.y - bar.min.y - half) / range, 0.0f, 1.0f) : 0.0f;
    } else {
        const float range = size.x - ColorSliderSelectorThickness;
        fraction = range > 0 ? math::Clamp((local.x - bar.min.x - half) / range, 0.0f, 1.0f) : 0.0f;
    }

    double value = sliderMin_ + (sliderMax_ - sliderMin_) * static_cast<double>(fraction);
    // 단계에 맞춘다(UE SSlider StepSize — 막대 최소 기준).
    if (delta_ > 0) {
        value = sliderMin_ + math::Floor((value - sliderMin_) / delta_ + 0.5) * delta_;
    }

    return math::Clamp(value, sliderMin_, sliderMax_);
}

void ColorSlider::GrowSliderMaximum(double value) noexcept {
    if (dynamicMaximum_ && value > sliderMax_) {
        sliderMax_ = value;
        InvalidatePaint();
    }
}

void ColorSlider::ApplyValue(double value, bool notify) noexcept {
    const double next = math::Clamp(value, spinMin_, spinMax_);
    value_ = next;
    GrowSliderMaximum(next);
    if (spin_) {
        (void)spin_->SetValue(next);
    }

    InvalidatePaint();
    if (notify) {
        changed_.ExecuteIfBound(next);
    }
}

Vec2 ColorSlider::ComputeDesiredSize(float) const noexcept {
    return orientation_ == ColorSliderOrientation::Vertical ? ColorSliderVerticalSize
                                                            : ColorSliderHorizontalSize;
}

Result<void> ColorSlider::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const Vec2 size = geometry.size;
    if (label_) {
        auto arranged = label_->ArrangeIfNeeded(
            geometry.MakeChild({ColorSliderLabelWidth, size.y}, {}, {}, {}));
        if (!arranged) {
            return arranged;
        }
    }

    if (spin_) {
        const float left = math::Max(0.0f, size.x - ColorSliderSpinWidth);
        return spin_->ArrangeIfNeeded(geometry.MakeChild(
            {math::Min(ColorSliderSpinWidth, size.x), size.y}, {1, 0, 0, 1, left, 0}, {}, {}));
    }

    return Result<void>::Success();
}

Result<void> ColorSlider::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const Box2<float> bar = BarBounds();
    const Vec2 barSize = bar.max - bar.min;
    if (!(barSize.x > 0) || !(barSize.y > 0)) {
        return Result<void>::Success();
    }

    const Geometry barGeometry =
        geometry.MakeChild(barSize, {1, 0, 0, 1, bar.min.x, bar.min.y}, {}, {});
    const float barRadius = style_.sliderBarRadius;
    const Vec4 radius{barRadius, barRadius, barRadius, barRadius};
    Result<void> painted = Result<void>::Success();
    if (alphaBackground_) {
        painted = PaintCheckerboard(list, barGeometry, radius, layer);
    }

    // 그라데이션: 스톱은 고르게, 세로면 시작 색이 아래다(UE Paint 126–252행).
    Array<GradientStop> stops(allocator_);
    if (painted && !stops.TryResize(gradient_.Size())) {
        painted = Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const bool vertical = orientation_ == ColorSliderOrientation::Vertical;
    for (usize i = 0; painted && i < gradient_.Size(); ++i) {
        const usize source = vertical ? gradient_.Size() - 1 - i : i;
        stops[i] = {static_cast<float>(i) / static_cast<float>(gradient_.Size() - 1),
                    ColorForDisplay(gradient_[source], useSrgb_)};
    }

    if (painted) {
        painted = list.TryAddGradient(barGeometry, stops.View(),
                                      vertical ? GradientAxis::Vertical : GradientAxis::Horizontal,
                                      radius, layer);
    }

    const StyleColorContext context = list.ColorContext();
    if (painted && style_.sliderSelector.mode != BrushMode::None) {
        const Box2<float> selector = SelectorBounds();
        painted = list.TryAddBrush(
            geometry.MakeChild(selector.max - selector.min,
                               {1, 0, 0, 1, selector.min.x, selector.min.y}, {}, {}),
            style_.sliderSelector.Resolve(list.Theme(), context), {1, 1, 1, 1}, layer);
    }

    const StyleBrush& border = dragging_  ? style_.inputBorderActive
                               : hovered_ ? style_.inputBorderHovered
                                          : style_.inputBorder;
    if (painted && border.mode != BrushMode::None) {
        painted = list.TryAddBrush(barGeometry, border.Resolve(list.Theme(), context), {1, 1, 1, 1},
                                   layer);
    }

    return painted;
}

PointerReply ColorSlider::OnPointerEvent(const PointerEvent& event) noexcept {
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    const Vec2 local = inverse.Apply(event.position);
    if (dragging_ &&
        (event.source != source_ || event.userId != user_ || event.pointerId != pointer_)) {
        return {};
    }

    if (event.type == PointerEventType::Down) {
        const Box2<float> bar = BarBounds();
        const bool inside = local.x >= bar.min.x && local.x <= bar.max.x && local.y >= bar.min.y &&
                            local.y <= bar.max.y;
        if (dragging_ || !inside ||
            (event.source == PointerSource::Mouse && event.button != input::MouseButton::Left)) {
            return {};
        }

        dragging_ = true;
        source_ = event.source;
        user_ = event.userId;
        pointer_ = event.pointerId;
        barBegin_.ExecuteIfBound();
        ApplyValue(ValueAt(local), true);
        return {.handled = true, .capture = true};
    }

    if (!dragging_) {
        return {};
    }

    if (event.type == PointerEventType::Move) {
        const double next = ValueAt(local);
        if (next != value_) {
            ApplyValue(next, true);
        }

        return {.handled = true};
    }

    if (event.type == PointerEventType::Up || event.type == PointerEventType::Cancel) {
        dragging_ = false;
        InvalidatePaint();
        barEnd_.ExecuteIfBound(value_);
        return {.handled = true, .releaseCapture = true};
    }

    return {.handled = true};
}

void ColorSlider::OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept {
    // capture를 잃으면 끌기를 끝낸다(값은 마지막 값 — 끝 사건으로 짝을 맞춘다).
    if (dragging_ && source == source_ && user == user_ && pointer == pointer_) {
        dragging_ = false;
        InvalidatePaint();
        barEnd_.ExecuteIfBound(value_);
    }
}

void ColorSlider::OnMouseEnter(uint32 user) noexcept {
    Element::OnMouseEnter(user);
    hovered_ = true;
    InvalidatePaint();
}

void ColorSlider::OnMouseLeave(uint32 user) noexcept {
    Element::OnMouseLeave(user);
    hovered_ = false;
    InvalidatePaint();
}

} // namespace rocks::ui
