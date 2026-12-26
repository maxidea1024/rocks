#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 능력이 듣는 입력을 눌렀을 때 시작할지다(Docs/Design/Abilities 6.7절).
ROCKS_ENUM()
enum class AbilityInputStart : uint8 {
    // 누를 때 한 번 시작해 본다.
    OnPressed,
    // 누를 때 시작해 보고, 누르고 있는 동안 돌고 있지 않으면 프레임마다 다시 해 본다. 연사 무기다.
    WhileHeld,
    // 시작하지 않는다. 도는 동안 OnInputPressed와 OnInputReleased만 받는다.
    Never,
};

} // namespace rocks
