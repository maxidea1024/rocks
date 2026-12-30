#pragma once

#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Input/InputTypes.h>

namespace rocks {

struct GameplayDebuggerSettings;

namespace detail {

// 한 줄에 드는 항목의 수다.
inline constexpr usize DebuggerSlotsPerRow = 10;

// 디버거 본체가 받는 키다(Docs/Design/GameplayDebugger 3.4절).
struct ROCKS_GAMEPLAYDEBUGGER_API DebuggerKeys {
    input::Key activation = input::Key::Apostrophe;
    input::Key nextRow = input::Key::NumpadAdd;
    input::Key previousRow = input::Key::NumpadSubtract;
    // 자유 카메라다. Shift, Ctrl, Alt 없이 누른다.
    input::Key camera = input::Key::Tab;
    // Ctrl과 함께 눌러 게임 UI를 숨기고 보인다.
    input::Key gameUi = input::Key::Grave;
    input::Key slots[DebuggerSlotsPerRow] = {
        input::Key::Numpad0, input::Key::Numpad1, input::Key::Numpad2, input::Key::Numpad3,
        input::Key::Numpad4, input::Key::Numpad5, input::Key::Numpad6, input::Key::Numpad7,
        input::Key::Numpad8, input::Key::Numpad9};

    // 설정의 키다. settings가 null이거나 비운 칸은 기본 키다.
    static DebuggerKeys From(const GameplayDebuggerSettings* settings) noexcept;

    bool Contains(input::Key key) const noexcept;
    // 두 곳에 적힌 첫 키다. 없으면 Key::None이다.
    input::Key FindRepeated() const noexcept;
};

// 이름이 적은 키보드 키다. 비었으면 fallback이고, 모르는 이름이나 키보드 키가 아니면
// Key::None이다.
input::Key ParseDebuggerKey(StringView name, input::Key fallback) noexcept;

} // namespace detail
} // namespace rocks
