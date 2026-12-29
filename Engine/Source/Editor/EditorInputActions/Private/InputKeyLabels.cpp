#include "InputKeyLabels.h"

#include "InputKeyCategory.h"

#include <Localization/Loc.h>
#include <Platform/Fatal.h>
#include <UiCore/KeyChord.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral InputKeyCategoryTexts[] = {
    Loc("InputKeyCategory.Gamepad", "Gamepad"), Loc("InputKeyCategory.Keyboard", "Keyboard"),
    Loc("InputKeyCategory.Mouse", "Mouse"),     Loc("InputKeyCategory.Touch", "Touch"),
    Loc("InputKeyCategory.Gesture", "Gesture"), Loc("InputKeyCategory.Unbound", "None"),
};
static_assert(sizeof(InputKeyCategoryTexts) / sizeof(InputKeyCategoryTexts[0]) ==
                  InputKeyCategoryCount,
              "category name table must match InputKeyCategory");

// input::MouseAxisKey 순서다(이름은 UE EKeys).
constexpr TextLiteral InputKeyMouseAxisTexts[] = {
    Loc("InputKey.MouseAxis.X", "Mouse X"),
    Loc("InputKey.MouseAxis.Y", "Mouse Y"),
    Loc("InputKey.MouseAxis.Wheel", "Mouse Wheel Axis"),
    Loc("InputKey.MouseAxis.XY", "Mouse XY 2D-Axis"),
};
static_assert(sizeof(InputKeyMouseAxisTexts) / sizeof(InputKeyMouseAxisTexts[0]) ==
                  input::MouseAxisKeyCount,
              "mouse axis name table must match input::MouseAxisKey");

// input::GamepadAxisKey 순서다(이름은 UE EKeys).
constexpr TextLiteral InputKeyGamepadAxisTexts[] = {
    Loc("InputKey.GamepadAxis.LeftX", "Gamepad Left Thumbstick X-Axis"),
    Loc("InputKey.GamepadAxis.LeftY", "Gamepad Left Thumbstick Y-Axis"),
    Loc("InputKey.GamepadAxis.RightX", "Gamepad Right Thumbstick X-Axis"),
    Loc("InputKey.GamepadAxis.RightY", "Gamepad Right Thumbstick Y-Axis"),
    Loc("InputKey.GamepadAxis.LeftTrigger", "Gamepad Left Trigger Axis"),
    Loc("InputKey.GamepadAxis.RightTrigger", "Gamepad Right Trigger Axis"),
    Loc("InputKey.GamepadAxis.LeftStick", "Gamepad Left Thumbstick 2D-Axis"),
    Loc("InputKey.GamepadAxis.RightStick", "Gamepad Right Thumbstick 2D-Axis"),
};
static_assert(sizeof(InputKeyGamepadAxisTexts) / sizeof(InputKeyGamepadAxisTexts[0]) ==
                  input::GamepadAxisKeyCount,
              "gamepad axis name table must match input::GamepadAxisKey");

// input::TouchGesture 순서다.
constexpr TextLiteral InputKeyGestureTexts[] = {
    Loc("InputKey.Gesture.Pinch", "Pinch"),
    Loc("InputKey.Gesture.Rotate", "Rotate"),
    Loc("InputKey.Gesture.Flick", "Flick"),
};
static_assert(sizeof(InputKeyGestureTexts) / sizeof(InputKeyGestureTexts[0]) ==
                  input::TouchGestureCount,
              "gesture name table must match input::TouchGesture");

constexpr TextLiteral InputKeyTouchPattern =
    Loc("InputKey.Touch", "Touch {Number}", {.note = "Number is the finger number, from 1."});

} // namespace

InputKeyCategory InputKeyCategoryOf(input::InputKey key) noexcept {
    if (!key.IsValid()) {
        return InputKeyCategory::Unbound;
    }

    switch (key.kind) {
    case input::InputKeyKind::Keyboard:
        return InputKeyCategory::Keyboard;
    case input::InputKeyKind::MouseButton:
    case input::InputKeyKind::MouseAxis:
        return InputKeyCategory::Mouse;
    case input::InputKeyKind::GamepadButton:
    case input::InputKeyKind::GamepadAxis:
        return InputKeyCategory::Gamepad;
    case input::InputKeyKind::Touch:
        return InputKeyCategory::Touch;
    case input::InputKeyKind::Gesture:
        return InputKeyCategory::Gesture;
    case input::InputKeyKind::None:
        break;
    }

    return InputKeyCategory::Unbound;
}

Text InputKeyCategoryName(InputKeyCategory category) noexcept {
    if (category >= InputKeyCategory::Count) {
        platform::Fatal("InputKeyCategoryName received a value outside InputKeyCategory::Count");
    }

    return InputKeyCategoryTexts[static_cast<uint32>(category)];
}

Text InputKeyDisplayName(input::InputKey key) noexcept {
    if (!key.IsValid()) {
        return InputKeyCategoryName(InputKeyCategory::Unbound);
    }

    switch (key.kind) {
    case input::InputKeyKind::Keyboard:
        return ui::KeyDisplayName(static_cast<input::Key>(key.code));
    case input::InputKeyKind::MouseButton:
        return ui::MouseButtonDisplayName(static_cast<input::MouseButton>(key.code));
    case input::InputKeyKind::MouseAxis:
        return InputKeyMouseAxisTexts[key.code];
    case input::InputKeyKind::GamepadButton:
        return ui::GamepadButtonDisplayName(static_cast<input::GamepadButton>(key.code));
    case input::InputKeyKind::GamepadAxis:
        return InputKeyGamepadAxisTexts[key.code];
    case input::InputKeyKind::Touch:
        return Text::Format(Text(InputKeyTouchPattern),
                            {{"Number", Text::Integer(static_cast<int64>(key.code) + 1)}});
    case input::InputKeyKind::Gesture:
        return InputKeyGestureTexts[key.code];
    case input::InputKeyKind::None:
        break;
    }

    return InputKeyCategoryName(InputKeyCategory::Unbound);
}

Text StoredInputKeyDisplayName(StringView storedName) noexcept {
    if (IsUnknownInputKeyName(storedName)) {
        return Text::FromValue(storedName);
    }

    // 빈 이름은 NotFound라 빈 키가 된다.
    auto parsed = input::ParseInputKey(storedName);
    return InputKeyDisplayName(parsed ? parsed.Value() : input::InputKey{});
}

bool IsUnknownInputKeyName(StringView storedName) noexcept {
    return !storedName.IsEmpty() && !input::ParseInputKey(storedName).IsOk();
}

} // namespace rocks::editor
