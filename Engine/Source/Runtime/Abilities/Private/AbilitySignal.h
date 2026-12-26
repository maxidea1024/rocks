#pragma once

#include <Base/Types.h>

namespace rocks::detail {

// 도는 능력이 자기 task에 알리는 일이다(Docs/Design/Abilities 7.2절).
enum class AbilitySignal : uint8 {
    // 능력의 입력을 누르고 뗐다. OnInputPressed와 OnInputReleased를 부른 뒤에 온다.
    InputPressed,
    InputReleased,
    // 이름 붙은 상태를 끝낸다.
    EndState,
};

} // namespace rocks::detail
