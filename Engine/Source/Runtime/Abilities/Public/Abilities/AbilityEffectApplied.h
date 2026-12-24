#pragma once

#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AbilityEffectOutcome.h>
#include <Abilities/AbilityEffectRefusal.h>
#include <Base/Types.h>

namespace rocks {

// 효과 적용 한 번의 결과다(Docs/Design/Abilities 4.1절).
struct AbilityEffectApplied {
    AbilityEffectOutcome outcome = AbilityEffectOutcome::Refused;
    AbilityEffectRefusal refusal = AbilityEffectRefusal::None;
    // 대상에 그 수치가 없어 건너뛴 변경의 수다.
    uint32 skippedModifiers = 0;
    // 즉시 효과에서 바탕값에 쓰지 못한 변경의 수다. 까닭은 로그에 있다. 묶음의 CanExecute가 막은
    // 것은 세지 않는다.
    uint32 failedModifiers = 0;
    // 이번에 늘어난 쌓인 수다. 새로 붙었으면 그 수이고, 이미 가득 쌓였으면 0이다. 붙지 않았으면
    // 0이다.
    uint32 addedStacks = 0;
    // 붙은 효과다. 쌓였으면 이미 있던 효과의 것이다. 붙이는 동안 게임 코드가 지웠을 수도 있다.
    AbilityEffectHandle effect{};
};

} // namespace rocks
