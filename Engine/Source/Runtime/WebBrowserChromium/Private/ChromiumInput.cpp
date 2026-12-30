#include "ChromiumInput.h"

namespace rocks::web {

namespace {

using input::Key;

constexpr int32 OffsetFrom(Key key, Key first, int32 base) noexcept {
    return base + static_cast<int32>(key) - static_cast<int32>(first);
}

constexpr bool Between(Key key, Key first, Key last) noexcept {
    return key >= first && key <= last;
}

} // namespace

int32 ChromiumKeyCode(Key key) noexcept {
    if (Between(key, Key::A, Key::Z)) {
        return OffsetFrom(key, Key::A, 'A');
    }

    if (Between(key, Key::Digit0, Key::Digit9)) {
        return OffsetFrom(key, Key::Digit0, '0');
    }

    if (Between(key, Key::F1, Key::F12)) {
        return OffsetFrom(key, Key::F1, 0x70);
    }

    if (Between(key, Key::Numpad0, Key::Numpad9)) {
        return OffsetFrom(key, Key::Numpad0, 0x60);
    }

    switch (key) {
    case Key::Backspace:
        return 0x08;
    case Key::Tab:
        return 0x09;
    case Key::Enter:
    case Key::NumpadEnter:
        return 0x0D;
    case Key::LeftShift:
    case Key::RightShift:
        return 0x10;
    case Key::LeftControl:
    case Key::RightControl:
        return 0x11;
    case Key::LeftAlt:
    case Key::RightAlt:
        return 0x12;
    case Key::Pause:
        return 0x13;
    case Key::CapsLock:
        return 0x14;
    case Key::Escape:
        return 0x1B;
    case Key::Space:
        return 0x20;
    case Key::PageUp:
        return 0x21;
    case Key::PageDown:
        return 0x22;
    case Key::End:
        return 0x23;
    case Key::Home:
        return 0x24;
    case Key::Left:
        return 0x25;
    case Key::Up:
        return 0x26;
    case Key::Right:
        return 0x27;
    case Key::Down:
        return 0x28;
    case Key::Insert:
        return 0x2D;
    case Key::Delete:
        return 0x2E;
    case Key::LeftSuper:
        return 0x5B;
    case Key::RightSuper:
        return 0x5C;
    case Key::NumpadMultiply:
        return 0x6A;
    case Key::NumpadAdd:
        return 0x6B;
    case Key::NumpadSubtract:
        return 0x6D;
    case Key::NumpadDecimal:
        return 0x6E;
    case Key::NumpadDivide:
        return 0x6F;
    case Key::Semicolon:
        return 0xBA;
    case Key::Equals:
        return 0xBB;
    case Key::Comma:
        return 0xBC;
    case Key::Minus:
        return 0xBD;
    case Key::Period:
        return 0xBE;
    case Key::Slash:
        return 0xBF;
    case Key::Grave:
        return 0xC0;
    case Key::LeftBracket:
        return 0xDB;
    case Key::Backslash:
        return 0xDC;
    case Key::RightBracket:
        return 0xDD;
    case Key::Apostrophe:
        return 0xDE;
    default:
        return 0;
    }
}

uint32 ChromiumModifiers(const BrowserModifiers& modifiers) noexcept {
    uint32 flags = CEF_EVENTFLAG_NONE;
    flags |= modifiers.shift ? static_cast<uint32>(CEF_EVENTFLAG_SHIFT_DOWN) : 0u;
    flags |= modifiers.control ? static_cast<uint32>(CEF_EVENTFLAG_CONTROL_DOWN) : 0u;
    flags |= modifiers.alt ? static_cast<uint32>(CEF_EVENTFLAG_ALT_DOWN) : 0u;
    flags |= modifiers.super ? static_cast<uint32>(CEF_EVENTFLAG_COMMAND_DOWN) : 0u;
    return flags;
}

uint32 ChromiumButtons(uint8 heldButtons) noexcept {
    constexpr uint32 Flags[] = {CEF_EVENTFLAG_LEFT_MOUSE_BUTTON, CEF_EVENTFLAG_RIGHT_MOUSE_BUTTON,
                                CEF_EVENTFLAG_MIDDLE_MOUSE_BUTTON, CEF_EVENTFLAG_BACK_MOUSE_BUTTON,
                                CEF_EVENTFLAG_FORWARD_MOUSE_BUTTON};
    static_assert(sizeof(Flags) / sizeof(Flags[0]) == static_cast<usize>(input::MouseButton::Count),
                  "Flags follows the MouseButton order");
    uint32 result = 0;
    for (usize index = 0; index < sizeof(Flags) / sizeof(Flags[0]); ++index) {
        if ((heldButtons & (1u << index)) != 0) {
            result |= Flags[index];
        }
    }

    return result;
}

uint32 ChromiumKeyLocation(Key key) noexcept {
    switch (key) {
    case Key::LeftShift:
    case Key::LeftControl:
    case Key::LeftAlt:
    case Key::LeftSuper:
        return CEF_EVENTFLAG_IS_LEFT;
    case Key::RightShift:
    case Key::RightControl:
    case Key::RightAlt:
    case Key::RightSuper:
        return CEF_EVENTFLAG_IS_RIGHT;
    default:
        return Between(key, Key::Numpad0, Key::NumpadEnter)
                   ? static_cast<uint32>(CEF_EVENTFLAG_IS_KEY_PAD)
                   : 0u;
    }
}

} // namespace rocks::web
