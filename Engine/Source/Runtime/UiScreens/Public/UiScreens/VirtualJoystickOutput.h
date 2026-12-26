#pragma once

#include <Input/InputEvent.h>

namespace rocks::ui {

// 화면 터치 조작이 지금 누르고 있는 값 전체다(VirtualJoystickState::TakeOutput). 변화가 아니라
// 상태다: 받는 쪽이 지난 값과 비교해 놓음을 보낸다(Docs/Design/TouchInput.ko.md 5.3절).
struct VirtualJoystickOutput {
    static constexpr uint32 KeyWordBits = 64;
    static constexpr uint32 KeyWords = (input::KeyCount + KeyWordBits - 1) / KeyWordBits;

    // 패드 키를 가진 컨트롤이 하나라도 잡혀 있으면 connected가 참이다. axes 가운데 뜻이 있는 것은
    // virtualAxes의 축뿐이다. InputEvent::VirtualGamepad에 그대로 넣는다.
    input::GamepadSnapshot gamepad;
    uint32 virtualAxes = 0;
    // 누르고 있는 키보드 키의 비트 집합이다(input::Key 순서).
    uint64 keys[KeyWords] = {};
    // 지난 TakeOutput 뒤에 놓였다가 다시 눌린 패드 버튼과 키다(지금 눌림에도 들어 있다). 받는 쪽이
    // 놓음을 먼저 보내야 두 번째 누름이 사라지지 않는다.
    uint32 repressedButtons = 0;
    uint64 repressedKeys[KeyWords] = {};

    bool IsKeyDown(input::Key key) const noexcept {
        return HasKey(keys, key);
    }

    bool IsKeyRepressed(input::Key key) const noexcept {
        return HasKey(repressedKeys, key);
    }

    // key가 비트 집합에 있는지다. 범위 밖 키는 거짓이다.
    static bool HasKey(const uint64 (&words)[KeyWords], input::Key key) noexcept {
        const uint32 code = static_cast<uint32>(key);
        return code < input::KeyCount &&
               (words[code / KeyWordBits] & (uint64{1} << (code % KeyWordBits))) != 0;
    }
};

} // namespace rocks::ui
