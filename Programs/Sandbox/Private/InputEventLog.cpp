#include "InputEventLog.h"

#include <Core/Diagnostics/Log.h>

namespace sandbox {

using namespace rocks;

namespace {

inline constexpr LogCategory LogSandboxInput{"Sandbox.Input"};

const char* InputLogButtonName(input::MouseButton button) noexcept {
    switch (button) {
    case input::MouseButton::Left:
        return "Left";
    case input::MouseButton::Right:
        return "Right";
    case input::MouseButton::Middle:
        return "Middle";
    case input::MouseButton::X1:
        return "X1";
    case input::MouseButton::X2:
        return "X2";
    case input::MouseButton::Count:
        break;
    }

    return "Unknown";
}

bool SameGamepad(const input::GamepadSnapshot& left, const input::GamepadSnapshot& right) noexcept {
    if (left.connected != right.connected || left.buttons != right.buttons) {
        return false;
    }

    for (uint32 axis = 0; axis < input::GamepadAxisCount; ++axis) {
        if (left.axes[axis] != right.axes[axis]) {
            return false;
        }
    }

    return true;
}

} // namespace

void InputEventLog::Write(Span<const input::InputEvent> events) noexcept {
    for (const input::InputEvent& event : events) {
        switch (event.type) {
        case input::InputEventType::KeyDown:
            Log::Info(LogSandboxInput, "KeyDown {Key} repeat {Repeat}", input::KeyName(event.key),
                      event.repeat);
            break;
        case input::InputEventType::KeyUp:
            Log::Info(LogSandboxInput, "KeyUp {Key}", input::KeyName(event.key));
            break;
        case input::InputEventType::Text:
            Log::Info(LogSandboxInput, "Text code point {CodePoint}", event.codePoint);
            break;
        case input::InputEventType::MouseMove:
            Log::Info(LogSandboxInput, "MouseMove ({X}, {Y})", event.x, event.y);
            break;
        case input::InputEventType::MouseDown:
            Log::Info(LogSandboxInput, "MouseDown {Button} at ({X}, {Y}) click {Count}",
                      InputLogButtonName(event.mouseButton), event.x, event.y,
                      static_cast<uint32>(event.clickCount));
            break;
        case input::InputEventType::MouseUp:
            Log::Info(LogSandboxInput, "MouseUp {Button} at ({X}, {Y})",
                      InputLogButtonName(event.mouseButton), event.x, event.y);
            break;
        case input::InputEventType::MouseWheel:
            Log::Info(LogSandboxInput, "MouseWheel {Wheel} at ({X}, {Y})", event.wheel, event.x,
                      event.y);
            break;
        case input::InputEventType::PointerCaptureLost:
            Log::Info(LogSandboxInput, "PointerCaptureLost");
            break;
        case input::InputEventType::GamepadState:
            WriteGamepad(event);
            break;
        case input::InputEventType::TouchBegan:
        case input::InputEventType::TouchMoved:
        case input::InputEventType::TouchEnded:
            Log::Info(LogSandboxInput,
                      "{Type} {Index} at ({X}, {Y}) force {Force} reported {Reported} "
                      "cancelled {Cancelled}",
                      event.type == input::InputEventType::TouchBegan   ? "TouchBegan"
                      : event.type == input::InputEventType::TouchMoved ? "TouchMoved"
                                                                        : "TouchEnded",
                      static_cast<uint32>(event.touchIndex), event.x, event.y, event.force,
                      event.hasForce, event.cancelled);
            break;
        case input::InputEventType::FocusLost:
            Log::Info(LogSandboxInput, "FocusLost");
            break;
        case input::InputEventType::MouseLeave:
            Log::Info(LogSandboxInput, "MouseLeave");
            break;
        case input::InputEventType::VirtualGamepadState:
        case input::InputEventType::TextInputMethod:
        case input::InputEventType::NonClientPressed:
            // 창 backend가 만든 키·포인터·패드 값이 아니다.
            break;
        }
    }
}

void InputEventLog::WriteGamepad(const input::InputEvent& event) noexcept {
    if (event.gamepadIndex >= input::MaxGamepads) {
        return;
    }

    input::GamepadSnapshot& last = gamepads_[event.gamepadIndex];
    if (SameGamepad(last, event.gamepad)) {
        return;
    }

    last = event.gamepad;
    const auto axis = [&last](input::GamepadAxis value) noexcept {
        return last.axes[static_cast<uint32>(value)];
    };
    Log::Info(LogSandboxInput,
              "Gamepad {Index} connected {Connected} buttons {Buttons} left ({LeftX}, {LeftY}) "
              "right ({RightX}, {RightY}) triggers ({LeftTrigger}, {RightTrigger})",
              static_cast<uint32>(event.gamepadIndex), last.connected, last.buttons,
              axis(input::GamepadAxis::LeftX), axis(input::GamepadAxis::LeftY),
              axis(input::GamepadAxis::RightX), axis(input::GamepadAxis::RightY),
              axis(input::GamepadAxis::LeftTrigger), axis(input::GamepadAxis::RightTrigger));
}

} // namespace sandbox
