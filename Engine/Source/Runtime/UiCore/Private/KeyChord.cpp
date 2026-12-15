#include <UiCore/KeyChord.h>

#include <Localization/Loc.h>
#include <Platform/Fatal.h>

namespace rocks::ui {

namespace {

constexpr const char* mouseNames[] = {"MouseLeft", "MouseRight", "MouseMiddle", "MouseX1",
                                      "MouseX2"};
constexpr const char* gamepadNames[] = {
    "GamepadSouth",        "GamepadEast",          "GamepadWest",   "GamepadNorth",
    "GamepadLeftShoulder", "GamepadRightShoulder", "GamepadBack",   "GamepadStart",
    "GamepadLeftThumb",    "GamepadRightThumb",    "GamepadDPadUp", "GamepadDPadDown",
    "GamepadDPadLeft",     "GamepadDPadRight"};
static_assert(sizeof(mouseNames) / sizeof(*mouseNames) == input::MouseButtonCount);
static_assert(sizeof(gamepadNames) / sizeof(*gamepadNames) == input::GamepadButtonCount);

// 키 표시 이름이다(Key::A부터 — None은 이름이 없다). UE EKeys 긴 표시 이름(InputCoreTypes.cpp)을
// 따른다: 글자·숫자·억음은 FText::FromString처럼 값(Invariant), 그 밖은 LOCTEXT처럼 Loc다
// (Docs/Design/Localization 8.5절 LZ3k3b 표).
constexpr TextLiteral KeyChordKeyNames[] = {
    Invariant("A"),
    Invariant("B"),
    Invariant("C"),
    Invariant("D"),
    Invariant("E"),
    Invariant("F"),
    Invariant("G"),
    Invariant("H"),
    Invariant("I"),
    Invariant("J"),
    Invariant("K"),
    Invariant("L"),
    Invariant("M"),
    Invariant("N"),
    Invariant("O"),
    Invariant("P"),
    Invariant("Q"),
    Invariant("R"),
    Invariant("S"),
    Invariant("T"),
    Invariant("U"),
    Invariant("V"),
    Invariant("W"),
    Invariant("X"),
    Invariant("Y"),
    Invariant("Z"),
    Invariant("0"),
    Invariant("1"),
    Invariant("2"),
    Invariant("3"),
    Invariant("4"),
    Invariant("5"),
    Invariant("6"),
    Invariant("7"),
    Invariant("8"),
    Invariant("9"),
    Loc("KeyChord.Key.F1", "F1"),
    Loc("KeyChord.Key.F2", "F2"),
    Loc("KeyChord.Key.F3", "F3"),
    Loc("KeyChord.Key.F4", "F4"),
    Loc("KeyChord.Key.F5", "F5"),
    Loc("KeyChord.Key.F6", "F6"),
    Loc("KeyChord.Key.F7", "F7"),
    Loc("KeyChord.Key.F8", "F8"),
    Loc("KeyChord.Key.F9", "F9"),
    Loc("KeyChord.Key.F10", "F10"),
    Loc("KeyChord.Key.F11", "F11"),
    Loc("KeyChord.Key.F12", "F12"),
    Loc("KeyChord.Key.Escape", "Escape"),
    Loc("KeyChord.Key.Enter", "Enter"),
    Loc("KeyChord.Key.Tab", "Tab"),
    Loc("KeyChord.Key.Backspace", "Backspace"),
    Loc("KeyChord.Key.Space", "Space Bar"),
    Loc("KeyChord.Key.Insert", "Insert"),
    Loc("KeyChord.Key.Delete", "Delete"),
    Loc("KeyChord.Key.Home", "Home"),
    Loc("KeyChord.Key.End", "End"),
    Loc("KeyChord.Key.PageUp", "Page Up"),
    Loc("KeyChord.Key.PageDown", "Page Down"),
    Loc("KeyChord.Key.Left", "Left"),
    Loc("KeyChord.Key.Right", "Right"),
    Loc("KeyChord.Key.Up", "Up"),
    Loc("KeyChord.Key.Down", "Down"),
    Loc("KeyChord.Key.LeftShift", "Left Shift"),
    Loc("KeyChord.Key.RightShift", "Right Shift"),
    Loc("KeyChord.Key.LeftControl", "Left Ctrl"),
    Loc("KeyChord.Key.RightControl", "Right Ctrl"),
    Loc("KeyChord.Key.LeftAlt", "Left Alt"),
    Loc("KeyChord.Key.RightAlt", "Right Alt"),
    Loc("KeyChord.Key.LeftSuper", "Left Cmd"),
    Loc("KeyChord.Key.RightSuper", "Right Cmd"),
    Loc("KeyChord.Key.Minus", "Hyphen"),
    Loc("KeyChord.Key.Equals", "Equals"),
    Loc("KeyChord.Key.LeftBracket", "Left Bracket"),
    Loc("KeyChord.Key.RightBracket", "Right Bracket"),
    Loc("KeyChord.Key.Backslash", "Backslash"),
    Loc("KeyChord.Key.Semicolon", "Semicolon"),
    Loc("KeyChord.Key.Apostrophe", "Apostrophe"),
    Loc("KeyChord.Key.Comma", "Comma"),
    Loc("KeyChord.Key.Period", "Period"),
    Loc("KeyChord.Key.Slash", "Slash"),
    Invariant("`"),
    Loc("KeyChord.Key.CapsLock", "Caps Lock"),
    Loc("KeyChord.Key.Numpad0", "Num 0"),
    Loc("KeyChord.Key.Numpad1", "Num 1"),
    Loc("KeyChord.Key.Numpad2", "Num 2"),
    Loc("KeyChord.Key.Numpad3", "Num 3"),
    Loc("KeyChord.Key.Numpad4", "Num 4"),
    Loc("KeyChord.Key.Numpad5", "Num 5"),
    Loc("KeyChord.Key.Numpad6", "Num 6"),
    Loc("KeyChord.Key.Numpad7", "Num 7"),
    Loc("KeyChord.Key.Numpad8", "Num 8"),
    Loc("KeyChord.Key.Numpad9", "Num 9"),
    Loc("KeyChord.Key.NumpadAdd", "Num +"),
    Loc("KeyChord.Key.NumpadSubtract", "Num -"),
    Loc("KeyChord.Key.NumpadMultiply", "Num *"),
    Loc("KeyChord.Key.NumpadDivide", "Num /"),
    Loc("KeyChord.Key.NumpadDecimal", "Num ."),
    Loc("KeyChord.Key.NumpadEnter", "Num Enter"),
    Loc("KeyChord.Key.Back", "Android Back"),
    Loc("KeyChord.Key.Pause", "Pause"),
};
static_assert(sizeof(KeyChordKeyNames) / sizeof(*KeyChordKeyNames) == input::KeyCount - 1);

constexpr TextLiteral KeyChordMouseNames[] = {
    Loc("KeyChord.Mouse.Left", "Left Mouse Button"),
    Loc("KeyChord.Mouse.Right", "Right Mouse Button"),
    Loc("KeyChord.Mouse.Middle", "Middle Mouse Button"),
    Loc("KeyChord.Mouse.X1", "Thumb Mouse Button"),
    Loc("KeyChord.Mouse.X2", "Thumb Mouse Button 2"),
};
static_assert(sizeof(KeyChordMouseNames) / sizeof(*KeyChordMouseNames) == input::MouseButtonCount);

// UE 일반 패드 표지다(GetGamepadDisplayName의 EConsoleForGamepadLabels::None).
constexpr TextLiteral KeyChordGamepadNames[] = {
    Loc("KeyChord.Gamepad.South", "Gamepad Face Button Bottom"),
    Loc("KeyChord.Gamepad.East", "Gamepad Face Button Right"),
    Loc("KeyChord.Gamepad.West", "Gamepad Face Button Left"),
    Loc("KeyChord.Gamepad.North", "Gamepad Face Button Top"),
    Loc("KeyChord.Gamepad.LeftShoulder", "Gamepad Left Shoulder"),
    Loc("KeyChord.Gamepad.RightShoulder", "Gamepad Right Shoulder"),
    Loc("KeyChord.Gamepad.Back", "Gamepad Special Left"),
    Loc("KeyChord.Gamepad.Start", "Gamepad Special Right"),
    Loc("KeyChord.Gamepad.LeftThumb", "Gamepad Left Thumbstick Button"),
    Loc("KeyChord.Gamepad.RightThumb", "Gamepad Right Thumbstick Button"),
    Loc("KeyChord.Gamepad.DPadUp", "Gamepad D-pad Up"),
    Loc("KeyChord.Gamepad.DPadDown", "Gamepad D-pad Down"),
    Loc("KeyChord.Gamepad.DPadLeft", "Gamepad D-pad Left"),
    Loc("KeyChord.Gamepad.DPadRight", "Gamepad D-pad Right"),
};
static_assert(sizeof(KeyChordGamepadNames) / sizeof(*KeyChordGamepadNames) ==
              input::GamepadButtonCount);

// 수정키 이름과 패턴이다(UE InputChord.cpp KeyName_*·ModAppender·FourModifiers·InputText).
constexpr TextLiteral KeyChordControlName = Loc("KeyChord.Control", "Ctrl");
constexpr TextLiteral KeyChordCommandName = Loc("KeyChord.Command", "Cmd");
constexpr TextLiteral KeyChordAltName = Loc("KeyChord.Alt", "Alt");
constexpr TextLiteral KeyChordOptionName = Loc("KeyChord.Option", "Option");
constexpr TextLiteral KeyChordShiftName = Loc("KeyChord.Shift", "Shift");
constexpr TextLiteral KeyChordAppender =
    Loc("KeyChord.Appender", "+", {.note = "Separator written after each held modifier key."});
constexpr TextLiteral KeyChordModifiersPattern = Loc(
    "KeyChord.Modifiers", "{Mod1}{Appender1}{Mod2}{Appender2}{Mod3}{Appender3}{Mod4}{Appender4}",
    {.note = "Held modifier keys in order; empty slots are blank."});
constexpr TextLiteral KeyChordFormatPattern =
    Loc("KeyChord.Format", "{Modifiers}{Key}",
        {.note = "A shortcut: held modifier keys, then the key name."});

// FourModifiers 패턴의 자리 수다(Ctrl·Cmd·Alt·Shift).
constexpr usize KeyChordModifierSlots = 4;

// 단축키의 키·버튼 표시 이름이다(IsValid면 키·마우스·패드 중 하나만 설정돼 있다).
Text KeyChordInputDisplayName(const KeyChord& chord) noexcept {
    if (chord.mouse < input::MouseButton::Count) {
        return MouseButtonDisplayName(chord.mouse);
    }

    if (chord.gamepad < input::GamepadButton::Count) {
        return GamepadButtonDisplayName(chord.gamepad);
    }

    return KeyDisplayName(chord.key);
}

} // namespace

bool KeyChord::IsValid() const noexcept {
    if (key >= input::Key::Count || mouse > input::MouseButton::Count ||
        gamepad > input::GamepadButton::Count) {
        return false;
    }

    const int sources = (key != input::Key::None) + (mouse != input::MouseButton::Count) +
                        (gamepad != input::GamepadButton::Count);
    return sources == 1 || *this == KeyChord{};
}

const char* KeyChord::InputName() const noexcept {
    if (mouse < input::MouseButton::Count) {
        return mouseNames[static_cast<uint32>(mouse)];
    }

    if (gamepad < input::GamepadButton::Count) {
        return gamepadNames[static_cast<uint32>(gamepad)];
    }

    return input::KeyName(key);
}

Text KeyDisplayName(input::Key key) noexcept {
    if (key == input::Key::None || key >= input::Key::Count) {
        platform::Fatal("KeyDisplayName received Key::None or a key outside Key::Count");
    }

    return KeyChordKeyNames[static_cast<uint32>(key) - 1];
}

Text MouseButtonDisplayName(input::MouseButton button) noexcept {
    if (button >= input::MouseButton::Count) {
        platform::Fatal("MouseButtonDisplayName received a button outside MouseButton::Count");
    }

    return KeyChordMouseNames[static_cast<uint32>(button)];
}

Text GamepadButtonDisplayName(input::GamepadButton button) noexcept {
    if (button >= input::GamepadButton::Count) {
        platform::Fatal("GamepadButtonDisplayName received a button outside GamepadButton::Count");
    }

    return KeyChordGamepadNames[static_cast<uint32>(button)];
}

Text KeyChordModifierText(const KeyChord& chord) noexcept {
    // UE 순서 Ctrl·Cmd·Alt·Shift(GetModifierText). Mac의 Alt 키 이름은 Option이다(UE
    // KeyName_Option).
    const TextLiteral altName = ROCKS_PLATFORM_MAC != 0 ? KeyChordOptionName : KeyChordAltName;
    const bool held[KeyChordModifierSlots] = {chord.control, chord.super, chord.alt, chord.shift};
    const TextLiteral names[KeyChordModifierSlots] = {KeyChordControlName, KeyChordCommandName,
                                                      altName, KeyChordShiftName};
    Text slots[KeyChordModifierSlots];
    Text appenders[KeyChordModifierSlots];
    usize count = 0;
    for (usize index = 0; index < KeyChordModifierSlots; ++index) {
        if (held[index]) {
            slots[count] = names[index];
            appenders[count] = KeyChordAppender;
            ++count;
        }
    }

    if (count == 0) {
        return Text::FromValue(StringView());
    }

    // 빈 자리는 빈 값이다(UE FText::GetEmpty — Format은 비어 있는 Text 인자를 받지 않는다).
    for (usize index = count; index < KeyChordModifierSlots; ++index) {
        slots[index] = Text::FromValue(StringView());
        appenders[index] = Text::FromValue(StringView());
    }

    return KeyChordModifiersPattern.Format({{"Mod1", slots[0]},
                                            {"Appender1", appenders[0]},
                                            {"Mod2", slots[1]},
                                            {"Appender2", appenders[1]},
                                            {"Mod3", slots[2]},
                                            {"Appender3", appenders[2]},
                                            {"Mod4", slots[3]},
                                            {"Appender4", appenders[3]}});
}

Result<Text> KeyChordText(const KeyChord& chord) noexcept {
    if (!chord.IsValid()) {
        return Result<Text>::Failure(ErrorCode::InvalidArgument);
    }

    // 빈 단축키(KeyChord{})도 IsValid지만 보일 글자가 없다("None"을 쓰지 않는다).
    if (chord == KeyChord{}) {
        return Result<Text>::Success(Text::FromValue(StringView()));
    }

    const Text modifiers = KeyChordModifierText(chord);
    const Text key = KeyChordInputDisplayName(chord);
    return Result<Text>::Success(
        KeyChordFormatPattern.Format({{"Modifiers", modifiers}, {"Key", key}}));
}

Result<KeyChord> KeyChord::FromInputName(StringView name) noexcept {
    for (uint32 i = 0; i < input::KeyCount; ++i) {
        const auto key = static_cast<input::Key>(i);
        if (name == input::KeyName(key)) {
            return Result<KeyChord>::Success({key});
        }
    }

    for (uint32 i = 0; i < input::MouseButtonCount; ++i) {
        if (name == mouseNames[i]) {
            return Result<KeyChord>::Success({.mouse = static_cast<input::MouseButton>(i)});
        }
    }

    for (uint32 i = 0; i < input::GamepadButtonCount; ++i) {
        if (name == gamepadNames[i]) {
            return Result<KeyChord>::Success({.gamepad = static_cast<input::GamepadButton>(i)});
        }
    }

    return Result<KeyChord>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::ui
