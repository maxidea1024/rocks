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

    bool IsKeyDown(input::Key key) const noexcept {
        const uint32 code = static_cast<uint32>(key);
        return code < input::KeyCount &&
               (keys[code / KeyWordBits] & (uint64{1} << (code % KeyWordBits))) != 0;
    }
};

} // namespace rocks::ui
