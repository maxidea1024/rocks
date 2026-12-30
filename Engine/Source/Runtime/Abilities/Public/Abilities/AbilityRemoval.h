#pragma once

#include <Base/Types.h>

namespace rocks {

// 능력을 빼는 방식이다(Docs/Design/Abilities 6.3절).
enum class AbilityRemoval : uint8 {
    // 돌고 있으면 취소하고 바로 뺀다(UE ClearAbility).
    Cancel,
    // 돌고 있으면 끝난 뒤에 뺀다(UE SetRemoveAbilityOnEnd). 그동안 새로 시작하지 않는다.
    WhenEnded,
};

} // namespace rocks
