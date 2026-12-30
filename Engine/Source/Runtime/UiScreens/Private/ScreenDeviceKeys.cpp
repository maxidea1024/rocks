#include <UiScreens/ScreenDeviceKeys.h>

namespace rocks::ui {

bool IsKeyForScreenDevice(input::InputKey key, ScreenInputDevice device) noexcept {
    if (!key.IsValid()) {
        return false;
    }

    switch (device) {
    case ScreenInputDevice::KeyboardMouse:
        return !key.IsTouch() && !key.IsGesture() && !key.IsGamepad();
    case ScreenInputDevice::Gamepad:
        return key.IsGamepad();
    case ScreenInputDevice::Touch:
        return key.IsTouch() || key.IsGesture();
    }

    return false;
}

input::InputKey FirstKeyForScreenDevice(Span<const input::InputKey> keys,
                                        ScreenInputDevice device) noexcept {
    for (const input::InputKey& key : keys) {
        if (IsKeyForScreenDevice(key, device)) {
            return key;
        }
    }

    return input::InputKey{};
}

bool IsScreenBackKey(input::InputKey key) noexcept {
    return key == input::InputKey::FromKey(input::Key::Escape) ||
           key == input::InputKey::FromKey(input::Key::Back) ||
           key == input::InputKey::FromGamepadButton(input::GamepadButton::East);
}

input::InputKey ScreenBackKeyFor(ScreenInputDevice device) noexcept {
    switch (device) {
    case ScreenInputDevice::KeyboardMouse:
        return input::InputKey::FromKey(input::Key::Escape);
    case ScreenInputDevice::Gamepad:
        return input::InputKey::FromGamepadButton(input::GamepadButton::East);
    case ScreenInputDevice::Touch:
        return input::InputKey::FromKey(input::Key::Back);
    }

    return input::InputKey{};
}

} // namespace rocks::ui
