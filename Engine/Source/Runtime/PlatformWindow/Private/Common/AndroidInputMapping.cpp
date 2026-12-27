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

// 문자 자리의 줄 하나다. keys는 왼쪽부터다.
template <usize Count>
input::Key AndroidRowKey(const input::Key (&keys)[Count], int32 offset) noexcept {
    return offset >= 0 && offset < static_cast<int32>(Count) ? keys[offset] : input::Key::None;
}

// US 자판에서 그 스캔 코드 자리의 문자 키다. 문자 자리가 아니면 None이다.
input::Key AndroidTextKeyAt(int32 scanCode) noexcept {
    using input::Key;
    constexpr Key Digits[] = {Key::Digit1, Key::Digit2, Key::Digit3, Key::Digit4,
                              Key::Digit5, Key::Digit6, Key::Digit7, Key::Digit8,
                              Key::Digit9, Key::Digit0, Key::Minus,  Key::Equals};
    constexpr Key Top[] = {Key::Q, Key::W, Key::E, Key::R, Key::T,           Key::Y,
                           Key::U, Key::I, Key::O, Key::P, Key::LeftBracket, Key::RightBracket};
    constexpr Key Home[] = {Key::A, Key::S, Key::D, Key::F,         Key::G,          Key::H,
                            Key::J, Key::K, Key::L, Key::Semicolon, Key::Apostrophe, Key::Grave};
    constexpr Key Bottom[] = {Key::Z, Key::X, Key::C,     Key::V,      Key::B,
                              Key::N, Key::M, Key::Comma, Key::Period, Key::Slash};
    if (scanCode >= ScanCodeZ) {
        return AndroidRowKey(Bottom, scanCode - ScanCodeZ);
    }

    if (scanCode == ScanCodeBackslash) {
        return Key::Backslash;
    }

    if (scanCode >= ScanCodeA) {
        return AndroidRowKey(Home, scanCode - ScanCodeA);
    }

    return scanCode >= ScanCodeQ ? AndroidRowKey(Top, scanCode - ScanCodeQ)
                                 : AndroidRowKey(Digits, scanCode - ScanCodeDigit1);
}

// 언어 자판이 자리를 옮기는 키코드인지다. mapped는 KeyFromKeyCode(code)다.
bool IsAndroidTextKey(int32 code, input::Key mapped) noexcept {
    using input::Key;
    if ((mapped >= Key::A && mapped <= Key::Digit9) ||
        (mapped >= Key::Minus && mapped <= Key::Grave)) {
        return true;
    }

    return code == KeyCodeAt || code == KeyCodePound || code == KeyCodeStar || code == KeyCodePlus;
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

input::Key KeyFromEvent(int32 code, int32 scanCode) noexcept {
    const input::Key mapped = KeyFromKeyCode(code);
    if (!IsAndroidTextKey(code, mapped)) {
        return mapped;
    }

    if (scanCode == ScanCodeIsoExtra) {
        return input::Key::None;
    }

    const input::Key position = AndroidTextKeyAt(scanCode);
    return position != input::Key::None ? position : mapped;
}

float ClampPressure(float pressure) noexcept {
    // NaN은 어느 비교도 참이 아니라 0이 된다.
    return pressure >= 1.0f ? 1.0f : (pressure > 0.0f ? pressure : 0.0f);
}

} // namespace rocks::platform::android
