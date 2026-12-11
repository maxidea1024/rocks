#include <UiScreens/HardwareVisibilityWidget.h>
#include <Core/Diagnostics/Log.h>
#include <UiFramework/Layout/SizeBox.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogHardwareVisibility{"UiScreens.HardwareVisibility"};

} // namespace

HardwareVisibilityWidget::HardwareVisibilityWidget(Allocator& allocator) noexcept
    : ContentWidget(allocator) {
    // 보일 때는 이 위젯의 visibility를 쓴다. 기본은 UE CommonHardwareVisibilityBorder VisibleType
    // (SelfHitTestInvisible)과 같다(Docs/Design/UiToolkit 46.2절 2항).
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
}

Result<SharedPtr<Element>> HardwareVisibilityWidget::CreatePanel(Allocator& allocator) noexcept {
    auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    return box ? Result<SharedPtr<Element>>::Success(Move(box.Value()))
               : Result<SharedPtr<Element>>::Failure(box.Error());
}

Visibility HardwareVisibilityWidget::HiddenVisibility() noexcept {
    if (hiddenMode_ == WidgetVisibility::Hidden || hiddenMode_ == WidgetVisibility::Collapsed) {
        hiddenWarned_ = false;
        return ToElement(hiddenMode_);
    }

    if (!hiddenWarned_) {
        hiddenWarned_ = true;
        Log::Warning(LogHardwareVisibility,
                     "Hardware visibility hidden mode {Mode} is not Hidden or Collapsed; using "
                     "Collapsed",
                     static_cast<uint8>(hiddenMode_));
    }

    return Visibility::Collapsed;
}

void HardwareVisibilityWidget::ApplyVisibility(Element& element) noexcept {
    const auto device = state_ ? state_->Device() : ScreenInputDevice::KeyboardMouse;
    const Visibility shown = AssignedVisibility();
    const Visibility hidden = HiddenVisibility();
    element.SetVisibility(HasInputDevice(deviceMask_, device) ? shown : hidden);
    // 구독은 값을 붙잡으므로 저장 값이 바뀌었으면 다시 붙인다.
    auto live = CachedElement();
    if (!handle_.IsValid() || live.Get() != &element ||
        (shown == subscribedShown_ && hidden == subscribedHidden_)) {
        return;
    }

    Unsubscribe();
    if (auto subscribed = Subscribe(live); !subscribed) {
        Log::Warning(LogHardwareVisibility,
                     "Hardware visibility could not follow device changes: {Error}",
                     ErrorCodeName(subscribed.Error()));
    }
}

void HardwareVisibilityWidget::Unsubscribe() noexcept {
    if (state_ && handle_.IsValid()) {
        state_->OnChanged().Remove(handle_);
    }

    handle_.Reset();
}

Result<void> HardwareVisibilityWidget::Subscribe(const SharedPtr<Element>& live) noexcept {
    if (!state_) {
        return Result<void>::Success();
    }

    const Visibility shown = AssignedVisibility();
    const Visibility hidden = HiddenVisibility();
    const WidgetInputDeviceMask mask = deviceMask_;
    auto subscription = state_->OnChanged().TryAddWeakLambda(
        live, [view = live.Get(), mask, shown, hidden](ScreenInputDevice device) noexcept {
            view->SetVisibility(HasInputDevice(mask, device) ? shown : hidden);
        });
    if (!subscription) {
        return Result<void>::Failure(subscription.Error());
    }

    handle_ = subscription.Value();
    subscribedShown_ = shown;
    subscribedHidden_ = hidden;
    return Result<void>::Success();
}

Result<SharedPtr<Element>>
HardwareVisibilityWidget::BuildElement(ObjectRegistry& objects) noexcept {
    auto view = PanelWidget::BuildElement(objects);
    if (!view) {
        return view;
    }

    Unsubscribe();
    auto result = Subscribe(view.Value());
    return result ? Move(view) : Result<SharedPtr<Element>>::Failure(result.Error());
}

Result<void>
HardwareVisibilityWidget::SetDeviceState(const SharedPtr<ScreenDeviceState>& state) noexcept {
    auto old = state_;
    auto oldHandle = handle_;
    state_ = state;
    handle_.Reset();
    if (auto live = CachedElement()) {
        auto subscribed = Subscribe(live);
        if (!subscribed) {
            state_ = Move(old);
            handle_ = oldHandle;
            return subscribed;
        }

        ApplyVisibility(*live);
    }

    if (old && oldHandle.IsValid()) {
        old->OnChanged().Remove(oldHandle);
    }

    return Result<void>::Success();
}

Result<void> HardwareVisibilityWidget::SetDeviceMask(uint8 mask, Visibility hidden) noexcept {
    if ((mask & ~AllScreenInputDevices) != 0 ||
        (hidden != Visibility::Hidden && hidden != Visibility::Collapsed)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const WidgetInputDeviceMask oldMask = deviceMask_;
    const WidgetVisibility oldHidden = hiddenMode_;
    deviceMask_ = static_cast<WidgetInputDeviceMask>(mask);
    hiddenMode_ = ToWidgetVisibility(hidden);
    auto changed = SetDeviceState(state_);
    if (!changed) {
        deviceMask_ = oldMask;
        hiddenMode_ = oldHidden;
    }

    return changed;
}

void HardwareVisibilityWidget::ReleaseElements() noexcept {
    Unsubscribe();
    PanelWidget::ReleaseElements();
}
} // namespace rocks::ui
