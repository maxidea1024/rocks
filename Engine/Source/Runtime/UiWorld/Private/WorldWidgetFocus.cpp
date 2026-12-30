#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetFocus.h>

namespace rocks::ui {

void WorldWidgetFocus::MoveTo(World& world, uint32 user, ObjectHandle component) noexcept {
    if (component_ == component) {
        return;
    }

    // 처리기가 이 focus를 다시 부를 수 있으므로 값을 먼저 바꾼다.
    const ObjectHandle previous = component_;
    component_ = component;
    input::GamepadSnapshot gamepads[input::MaxGamepads];
    for (uint32 index = 0; index < input::MaxGamepads; ++index) {
        gamepads[index] = gamepads_[index];
    }

    if (auto old =
            world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), previous)) {
        auto& widget = *old.Value().Get().Value();
        auto& app = widget.WindowApplication();
        for (uint32 index = 0; index < input::MaxGamepads; ++index) {
            if (gamepads[index].connected) {
                app.SyncGamepadState(user, index, {});
            }
        }

        (void)app.SetFocus(user, SharedPtr<Element>{});
        widget.RequestRedraw();
    }

    if (auto fresh =
            world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), component)) {
        auto& app = fresh.Value().Get().Value()->WindowApplication();
        for (uint32 index = 0; index < input::MaxGamepads; ++index) {
            if (gamepads[index].connected) {
                app.SyncGamepadState(user, index, gamepads[index]);
            }
        }
    }
}

void WorldWidgetFocus::NoteGamepad(const input::InputEvent& event) noexcept {
    if (event.type == input::InputEventType::GamepadState &&
        event.gamepadIndex < input::MaxGamepads) {
        gamepads_[event.gamepadIndex] = event.gamepad;
    }
}

Result<bool> WorldWidgetFocus::RouteKey(World& world, uint32 user,
                                        const input::InputEvent& event) noexcept {
    NoteGamepad(event);
    if (component_.IsNull()) {
        return Result<bool>::Success(false);
    }

    auto component =
        world.Objects().ResolveForWrite<WorldWidgetComponent>(world.Access(), component_);
    if (!component) {
        component_ = {};
        return Result<bool>::Success(false);
    }

    auto& widget = *component.Value().Get().Value();
    widget.RequestRedraw();
    return widget.RouteVirtualKey(user, event);
}

} // namespace rocks::ui
