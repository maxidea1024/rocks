#include "AndroidInputMapping.h"

#include "AndroidInputCodes.h"

namespace rocks::platform::android {

namespace {

// 소스 묶음의 비트가 모두 있는지다.
bool HasAndroidSource(int32 source, int32 kind) noexcept {
    return (source & kind) == kind;
}

input::Key AndroidKeyOffset(input::Key first, int32 delta) noexcept {
    return static_cast<input::Key>(static_cast<uint32>(first) + static_cast<uint32>(delta));
}

} // namespace

EventRoute RouteEvent(int32 eventType, int32 source) noexcept {
    const bool pad =
        HasAndroidSource(source, SourceGamepad) || HasAndroidSource(source, SourceJoystick);
    if (eventType == EventTypeKey) {
        if (HasAndroidSource(source, SourceMouse)) {
            return EventRoute::Discard;
        }

        return pad ? EventRoute::GamepadKey : EventRoute::Key;
    }

    if (eventType != EventTypeMotion) {
        return EventRoute::Unhandled;
    }

    if (HasAndroidSource(source, SourceJoystick)) {
        return EventRoute::GamepadAxes;
    }

    if (HasAndroidSource(source, SourceMouse)) {
        return EventRoute::Mouse;
    }

    return HasAndroidSource(source, SourceClassPointer) ? EventRoute::Touch : EventRoute::Unhandled;
}

input::Key KeyFromKeyCode(int32 code) noexcept {
    using input::Key;
    if (code >= KeyCodeA && code <= KeyCodeZ) {
        return AndroidKeyOffset(Key::A, code - KeyCodeA);
    }

    if (code >= KeyCodeDigit0 && code <= KeyCodeDigit9) {
        return AndroidKeyOffset(Key::Digit0, code - KeyCodeDigit0);
    }

    if (code >= KeyCodeF1 && code <= KeyCodeF12) {
        return AndroidKeyOffset(Key::F1, code - KeyCodeF1);
    }

    if (code >= KeyCodeNumpad0 && code <= KeyCodeNumpad9) {
        return AndroidKeyOffset(Key::Numpad0, code - KeyCodeNumpad0);
    }

    switch (code) {
    case KeyCodeEscape:
        return Key::Escape;
    case KeyCodeEnter:
        return Key::Enter;
    case KeyCodeTab:
        return Key::Tab;
    case KeyCodeBackspace:
        return Key::Backspace;
    case KeyCodeSpace:
        return Key::Space;
    case KeyCodeInsert:
        return Key::Insert;
    case KeyCodeForwardDelete:
        return Key::Delete;
    case KeyCodeMoveHome:
        return Key::Home;
    case KeyCodeMoveEnd:
        return Key::End;
    case KeyCodePageUp:
        return Key::PageUp;
    case KeyCodePageDown:
        return Key::PageDown;
    case KeyCodeDpadLeft:
        return Key::Left;
    case KeyCodeDpadRight:
        return Key::Right;
    case KeyCodeDpadUp:
        return Key::Up;
    case KeyCodeDpadDown:
        return Key::Down;
    case KeyCodeShiftLeft:
        return Key::LeftShift;
    case KeyCodeShiftRight:
        return Key::RightShift;
    case KeyCodeCtrlLeft:
        return Key::LeftControl;
    case KeyCodeCtrlRight:
        return Key::RightControl;
    case KeyCodeAltLeft:
        return Key::LeftAlt;
    case KeyCodeAltRight:
        return Key::RightAlt;
    case KeyCodeMetaLeft:
        return Key::LeftSuper;
    case KeyCodeMetaRight:
        return Key::RightSuper;
    case KeyCodeMinus:
        return Key::Minus;
    case KeyCodeEquals:
        return Key::Equals;
    case KeyCodeLeftBracket:
        return Key::LeftBracket;
    case KeyCodeRightBracket:
        return Key::RightBracket;
    case KeyCodeBackslash:
        return Key::Backslash;
    case KeyCodeSemicolon:
        return Key::Semicolon;
    case KeyCodeApostrophe:
        return Key::Apostrophe;
    case KeyCodeComma:
        return Key::Comma;
    case KeyCodePeriod:
        return Key::Period;
    case KeyCodeSlash:
        return Key::Slash;
    case KeyCodeGrave:
        return Key::Grave;
    case KeyCodeCapsLock:
        return Key::CapsLock;
    case KeyCodeNumpadAdd:
        return Key::NumpadAdd;
    case KeyCodeNumpadSubtract:
        return Key::NumpadSubtract;
    case KeyCodeNumpadMultiply:
        return Key::NumpadMultiply;
    case KeyCodeNumpadDivide:
        return Key::NumpadDivide;
    case KeyCodeNumpadDot:
        return Key::NumpadDecimal;
    case KeyCodeNumpadEnter:
        return Key::NumpadEnter;
    case KeyCodeBack:
        // 뒤로 가기는 소비하고 키 이벤트로만 넘긴다(앱을 끝내지 않는다 — UE와 같다).
        return Key::Back;
    case KeyCodeBreak:
        // Pause/Break다(UE AndroidPlatformInput.cpp 78행).
        return Key::Pause;
    default:
        return Key::None;
    }
}

float ClampPressure(float pressure) noexcept {
    // NaN은 어느 비교도 참이 아니라 0이 된다.
    return pressure >= 1.0f ? 1.0f : (pressure > 0.0f ? pressure : 0.0f);
}

} // namespace rocks::platform::android
