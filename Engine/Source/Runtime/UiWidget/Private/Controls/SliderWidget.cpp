#include <UiWidget/Controls/SliderWidget.generated.h>
#include "../Binding/BindLiveWidgetEvent.h"
#include <UiCore/Styles/GameWidgetStyles.h>
#include <UiFramework/Controls/Slider.h>

namespace rocks::ui {

SliderWidget::SliderWidget(Allocator& allocator) noexcept
    : controllerBegin_(allocator), controllerEnd_(allocator), captureBegin_(allocator),
      captureEnd_(allocator), changed_(allocator) {
}

Result<void> SliderWidget::SetRange(float minimum, float maximum) noexcept {
    if (!math::IsFinite(minimum) || !math::IsFinite(maximum) ||
        !math::IsFinite(maximum - minimum) || minimum >= maximum) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto live = CachedElement()) {
        auto ranged = StaticElementCast<Slider>(*live).SetRange(minimum, maximum);
        if (!ranged) {
            return ranged;
        }
    }

    minimum_ = minimum;
    maximum_ = maximum;
    // 범위가 값을 자르면 묶인 쪽도 따라오게 알린다.
    const float clamped = math::Clamp(value_, minimum, maximum);
    if (clamped != value_) {
        value_ = clamped;
        LogNotifyFailure(NotifyChanged<&SliderWidget::value_>(), "value");
    }

    return Result<void>::Success();
}

Result<void> SliderWidget::SetStep(float step) noexcept {
    if (!math::IsFinite(step) || step <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    step_ = step;
    if (auto live = CachedElement()) {
        return StaticElementCast<Slider>(*live).SetStep(step);
    }

    return Result<void>::Success();
}

void SliderWidget::SetVertical(bool vertical) noexcept {
    orientation_ = ToWidgetOrientation(vertical);
    if (auto live = CachedElement()) {
        StaticElementCast<Slider>(*live).SetVertical(vertical);
    }
}

void SliderWidget::SetSnapToStep(bool enabled) noexcept {
    snapToStep_ = enabled;
    if (auto live = CachedElement()) {
        StaticElementCast<Slider>(*live).SetSnapToStep(enabled);
    }
}

void SliderWidget::SetLocked(bool locked) noexcept {
    locked_ = locked;
    if (auto live = CachedElement()) {
        StaticElementCast<Slider>(*live).SetLocked(locked);
    }
}

void SliderWidget::SetIndentHandle(bool indent) noexcept {
    indentHandle_ = indent;
    if (auto live = CachedElement()) {
        StaticElementCast<Slider>(*live).SetIndentHandle(indent);
    }
}

Result<void> SliderWidget::SetTints(LinearColor bar, LinearColor handle) noexcept {
    if (!bar.IsFinite() || !handle.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    barTint_ = bar;
    handleTint_ = handle;
    if (auto live = CachedElement()) {
        auto& slider = StaticElementCast<Slider>(*live);
        slider.SetColor(bar);
        slider.SetHandleColor(handle);
    }

    return Result<void>::Success();
}

float SliderWidget::GetNormalizedValue() const noexcept {
    return (value_ - minimum_) / (maximum_ - minimum_);
}

void SliderWidget::SetRequiresControllerLock(bool required) noexcept {
    requiresControllerLock_ = required;
    if (auto live = CachedElement()) {
        StaticElementCast<Slider>(*live).SetRequiresControllerLock(required);
    }
}

Event<>& SliderWidget::OnControllerCaptureBegin() noexcept {
    return controllerBegin_;
}

Event<>& SliderWidget::OnControllerCaptureEnd() noexcept {
    return controllerEnd_;
}

Event<>& SliderWidget::OnCaptureBegin() noexcept {
    return captureBegin_;
}

Event<>& SliderWidget::OnCaptureEnd() noexcept {
    return captureEnd_;
}

float SliderWidget::Value() const noexcept {
    return value_;
}

Event<float>& SliderWidget::OnChanged() noexcept {
    return changed_;
}

Result<void> SliderWidget::SetValue(float value) noexcept {
    if (!math::IsFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const float next = math::Clamp(value, minimum_, maximum_);
    if (next == value_) {
        return Result<void>::Success();
    }

    value_ = next;
    if (auto element = CachedElement()) {
        ReapplyProperties(*element);
    }

    LogNotifyFailure(NotifyChanged<&SliderWidget::value_>(), "value");
    return Result<void>::Success();
}

void SliderWidget::ApplyProperties(Element& element, PropertyApplyReport& report) noexcept {
    report.Check("value", StaticElementCast<Slider>(element).SetValue(value_));
}

Result<SharedPtr<Element>> SliderWidget::BuildElement(ObjectRegistry& objects) noexcept {
    auto& allocator = objects.ObjectAllocator();
    auto slider = SharedPtr<Slider>::TryMake(allocator, allocator);
    if (!slider) {
        return Result<SharedPtr<Element>>::Failure(slider.Error());
    }

    // 게임 위젯 기본 스타일이다(UE USlider WidgetStyle = DefaultStyleCache의 UMGCoreStyle "Slider"
    // — Docs/Design/UiToolkit 20.11절).
    auto ready = slider.Value()->SetStyle(GameSliderStyle());
    if (ready) {
        ready = slider.Value()->SetRange(minimum_, maximum_);
    }

    if (ready) {
        ready = slider.Value()->SetStep(step_);
    }

    if (!ready) {
        return Result<SharedPtr<Element>>::Failure(ready.Error());
    }

    slider.Value()->SetRequiresControllerLock(requiresControllerLock_);
    slider.Value()->SetOnControllerCaptureBegin(BindLiveWidgetEvent(
        objects, Handle(), slider.Value().Get(), &SliderWidget::controllerBegin_));
    slider.Value()->SetOnControllerCaptureEnd(BindLiveWidgetEvent(
        objects, Handle(), slider.Value().Get(), &SliderWidget::controllerEnd_));
    slider.Value()->SetLocked(locked_);
    slider.Value()->SetIndentHandle(indentHandle_);
    slider.Value()->SetColor(barTint_);
    slider.Value()->SetHandleColor(handleTint_);
    slider.Value()->SetOnCaptureBegin(
        BindLiveWidgetEvent(objects, Handle(), slider.Value().Get(), &SliderWidget::captureBegin_));
    slider.Value()->SetOnCaptureEnd(
        BindLiveWidgetEvent(objects, Handle(), slider.Value().Get(), &SliderWidget::captureEnd_));
    slider.Value()->SetVertical(IsVertical(orientation_));
    slider.Value()->SetSnapToStep(snapToStep_);
    slider.Value()->SetOnChanged(Delegate<void(float)>::CreateLambda(
        [&objects, owner = Handle(), native = slider.Value().Get()](float amount) noexcept {
            auto widget = objects.ResolveForWrite<SliderWidget>(objects.OwnerAccess(), owner);
            if (!widget) {
                return;
            }

            auto* value = widget.Value().Get().Value();
            if (value->CachedElement().Get() != native) {
                return;
            }

            value->value_ = amount;
            value->LogNotifyFailure(value->NotifyChanged<&SliderWidget::value_>(), "value");
            value->changed_.Broadcast({objects, objects.OwnerAccess(), owner}, amount);
        }));
    return Result<SharedPtr<Element>>::Success(Move(slider.Value()));
}

} // namespace rocks::ui
