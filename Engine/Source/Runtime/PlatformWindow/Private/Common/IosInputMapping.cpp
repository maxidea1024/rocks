#include "IosInputMapping.h"

namespace rocks::platform::ios {

namespace {

// HID usage 구간의 첫 값이다(USB HID Usage Tables, Keyboard/Keypad page 0x07).
constexpr uint32 UsageA = 0x04;
constexpr uint32 UsageZ = 0x1D;
constexpr uint32 UsageDigit1 = 0x1E;
constexpr uint32 UsageDigit9 = 0x26;
constexpr uint32 UsageF1 = 0x3A;
constexpr uint32 UsageF12 = 0x45;
constexpr uint32 UsageKeypad1 = 0x59;
constexpr uint32 UsageKeypad9 = 0x61;

// 함수 키 사적 영역이다(UIKeyInputUpArrow 등이 쓴다).
constexpr uint32 IosFunctionKeyFirst = 0xF700;
constexpr uint32 IosFunctionKeyLast = 0xF8FF;
constexpr uint32 IosFirstPrintable = 0x20;
constexpr uint32 IosDeleteCodePoint = 0x7F;

input::Key HidOffset(input::Key first, uint32 delta) noexcept {
    return static_cast<input::Key>(static_cast<uint32>(first) + delta);
}

} // namespace

input::Key KeyFromHidUsage(uint32 usage) noexcept {
    using input::Key;
    if (usage >= UsageA && usage <= UsageZ) {
        return HidOffset(Key::A, usage - UsageA);
    }

    if (usage >= UsageDigit1 && usage <= UsageDigit9) {
        return HidOffset(Key::Digit1, usage - UsageDigit1);
    }

    if (usage >= UsageF1 && usage <= UsageF12) {
        return HidOffset(Key::F1, usage - UsageF1);
    }

    if (usage >= UsageKeypad1 && usage <= UsageKeypad9) {
        return HidOffset(Key::Numpad1, usage - UsageKeypad1);
    }

    switch (usage) {
    case 0x27:
        return Key::Digit0;
    case 0x28:
        return Key::Enter;
    case 0x29:
        return Key::Escape;
    case 0x2A:
        return Key::Backspace;
    case 0x2B:
        return Key::Tab;
    case 0x2C:
        return Key::Space;
    case 0x2D:
        return Key::Minus;
    case 0x2E:
        return Key::Equals;
    case 0x2F:
        return Key::LeftBracket;
    case 0x30:
        return Key::RightBracket;
    case 0x31:
        return Key::Backslash;
    case 0x33:
        return Key::Semicolon;
    case 0x34:
        return Key::Apostrophe;
    case 0x35:
        return Key::Grave;
    case 0x36:
        return Key::Comma;
    case 0x37:
        return Key::Period;
    case 0x38:
        return Key::Slash;
    case 0x39:
        return Key::CapsLock;
    case 0x48:
        // Pause다(UE IOSPlatformInput.cpp 51행 EUnrealKeyCode::Pause).
        return Key::Pause;
    case 0x49:
        return Key::Insert;
    case 0x4A:
        return Key::Home;
    case 0x4B:
        return Key::PageUp;
    case 0x4C:
        return Key::Delete;
    case 0x4D:
        return Key::End;
    case 0x4E:
        return Key::PageDown;
    case 0x4F:
        return Key::Right;
    case 0x50:
        return Key::Left;
    case 0x51:
        return Key::Down;
    case 0x52:
        return Key::Up;
    case 0x54:
        return Key::NumpadDivide;
    case 0x55:
        return Key::NumpadMultiply;
    case 0x56:
        return Key::NumpadSubtract;
    case 0x57:
        return Key::NumpadAdd;
    case 0x58:
        return Key::NumpadEnter;
    case 0x62:
        return Key::Numpad0;
    case 0x63:
        return Key::NumpadDecimal;
    case 0xE0:
        return Key::LeftControl;
    case 0xE1:
        return Key::LeftShift;
    case 0xE2:
        return Key::LeftAlt;
    case 0xE3:
        return Key::LeftSuper;
    case 0xE4:
        return Key::RightControl;
    case 0xE5:
        return Key::RightShift;
    case 0xE6:
        return Key::RightAlt;
    case 0xE7:
        return Key::RightSuper;
    default:
        return Key::None;
    }
}

PixelPoint ViewPointToPixels(double x, double y, double scale) noexcept {
    return {static_cast<float>(x * scale), static_cast<float>(y * scale)};
}

uint32 PointsToPixels(double points, double scale) noexcept {
    const double pixels = points * scale + 0.5;
    return pixels <= 0.0 ? 0u : static_cast<uint32>(pixels);
}

float TouchPressure(double force, double maximum, bool forceAvailable, bool& hasForce) noexcept {
    hasForce = forceAvailable && maximum > 0.0;
    if (!hasForce) {
        return 0.0f;
    }

    const double pressure = force / maximum;
    return pressure < 0.0 ? 0.0f : (pressure > 1.0 ? 1.0f : static_cast<float>(pressure));
}

bool IsTextCodePoint(uint32 codePoint) noexcept {
    return codePoint >= IosFirstPrintable && codePoint != IosDeleteCodePoint &&
           (codePoint < IosFunctionKeyFirst || codePoint > IosFunctionKeyLast);
}

} // namespace rocks::platform::ios
