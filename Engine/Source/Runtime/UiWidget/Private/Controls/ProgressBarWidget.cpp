#include <UiWidget/Controls/ProgressBarWidget.generated.h>

namespace rocks::ui {

Result<SharedPtr<Element>> ProgressBarWidget::BuildElement(ObjectRegistry& objects) noexcept {
    auto& allocator = objects.ObjectAllocator();
    auto made = SharedPtr<ProgressBar>::TryMake(allocator, allocator);
    if (!made) {
        return Result<SharedPtr<Element>>::Failure(made.Error());
    }

    auto initialized = made.Value()->SetDirection(Direction());
    if (!initialized) {
        return Result<SharedPtr<Element>>::Failure(initialized.Error());
    }

    initialized = made.Value()->SetFillStyle(ToElement(fillStyle_));
    if (initialized) {
        initialized = made.Value()->SetBorderPadding(borderPadding_);
    }

    if (initialized && widgetStyle_) {
        auto style = ToProgressBarStyle(*widgetStyle_);
        initialized =
            style ? made.Value()->SetStyle(style.Value()) : Result<void>::Failure(style.Error());
    }

    if (initialized && customFill_) {
        initialized = made.Value()->SetFillBrush(fillBrush_);
    }

    if (!initialized) {
        return Result<SharedPtr<Element>>::Failure(initialized.Error());
    }

    made.Value()->SetFillColor(fillColor_);
    bar_ = Move(made.Value());
    return Result<SharedPtr<Element>>::Success(bar_);
}

void ProgressBarWidget::ApplyProperties(Element&, PropertyApplyReport& report) noexcept {
    report.Check("value", bar_->SetValue(value_));
    bar_->SetMarquee(marquee_);
}

void ProgressBarWidget::ReleaseElements() noexcept {
    Widget::ReleaseElements();
    bar_.Reset();
}

Result<void> ProgressBarWidget::SetDirection(ProgressDirection direction) noexcept {
    if (direction > ProgressDirection::FromCenterVertical) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    direction_ = ToWidgetProgressDirection(direction);
    return bar_ ? bar_->SetDirection(direction) : Result<void>::Success();
}

ProgressDirection ProgressBarWidget::Direction() const noexcept {
    return ToElement(direction_);
}

Result<void> ProgressBarWidget::SetFillBrush(const Brush& brush) noexcept {
    if (!brush.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fillBrush_ = brush;
    customFill_ = true;
    return bar_ ? bar_->SetFillBrush(brush) : Result<void>::Success();
}

Result<void> ProgressBarWidget::SetWidgetStyle(const WidgetProgressBarStyle& style) noexcept {
    auto converted = ToProgressBarStyle(style);
    if (!converted) {
        return Result<void>::Failure(converted.Error());
    }

    if (bar_) {
        if (auto applied = bar_->SetStyle(converted.Value()); !applied) {
            return applied;
        }
    }

    widgetStyle_ = style;
    return Result<void>::Success();
}

const Optional<WidgetProgressBarStyle>& ProgressBarWidget::GetWidgetStyle() const noexcept {
    return widgetStyle_;
}

Result<void> ProgressBarWidget::SetFillColor(LinearColor color) noexcept {
    if (!color.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (color == fillColor_) {
        return Result<void>::Success();
    }

    fillColor_ = color;
    if (bar_) {
        bar_->SetFillColor(color);
    }

    LogNotifyFailure(NotifyChanged<&ProgressBarWidget::fillColor_>(), "fillColor");
    return Result<void>::Success();
}

Result<void> ProgressBarWidget::SetFillStyle(ProgressFillStyle style) noexcept {
    if (style > ProgressFillStyle::Mask) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fillStyle_ = ToWidgetProgressFillStyle(style);
    return bar_ ? bar_->SetFillStyle(style) : Result<void>::Success();
}

Result<void> ProgressBarWidget::SetBorderPadding(Vec2 padding) noexcept {
    if (!padding.IsFinite() || padding.x < 0 || padding.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    borderPadding_ = padding;
    return bar_ ? bar_->SetBorderPadding(padding) : Result<void>::Success();
}

void ProgressBarWidget::SetMarquee(bool enabled) noexcept {
    if (marquee_ == enabled) {
        return;
    }

    marquee_ = enabled;
    if (bar_) {
        bar_->SetMarquee(enabled);
    }

    LogNotifyFailure(NotifyChanged<&ProgressBarWidget::marquee_>(), "marquee");
}

bool ProgressBarWidget::IsMarquee() const noexcept {
    return marquee_;
}

float ProgressBarWidget::Value() const noexcept {
    return value_;
}

LinearColor ProgressBarWidget::FillColor() const noexcept {
    return fillColor_;
}

Result<void> ProgressBarWidget::SetValue(float value) noexcept {
    if (!math::IsFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const float next = math::Clamp(value, 0.0f, 1.0f);
    if (value_ != next) {
        if (bar_) {
            auto applied = bar_->SetValue(next);
            if (!applied) {
                return applied;
            }
        }

        value_ = next;
        LogNotifyFailure(NotifyChanged<&ProgressBarWidget::value_>(), "value");
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
