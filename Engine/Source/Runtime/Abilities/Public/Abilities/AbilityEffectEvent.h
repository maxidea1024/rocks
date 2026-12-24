#pragma once

#include <Abilities/AbilityEffectEventKind.h>
#include <Abilities/AbilityEffectHandle.h>
#include <Abilities/AbilityEffectRemoval.h>
#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct AbilityEffectContext;
struct AbilityEffectTemplate;

// 효과의 알림이다(Docs/Design/Abilities 4.7절). 참조는 부르는 동안만 유효하다.
struct AbilityEffectEvent {
    AbilityEffectEventKind kind = AbilityEffectEventKind::Applied;
    // 즉시 효과면 비었다. Blocked면 막은 효과다.
    AbilityEffectHandle effect{};
    // 효과가 적용된 AbilitySystemComponent다.
    ObjectHandle target{};
    const AbilityEffectTemplate& data;
    const AbilityEffectContext& context;
    float level = 0.0f;
    // StacksChanged면 앞에 알린 수다. 아니면 stacks와 같다.
    uint32 oldStacks = 0;
    // 부르는 때의 수다. 앞의 알림이 효과를 고쳤으면 고친 뒤의 수다.
    uint32 stacks = 0;
    bool inhibited = false;
    // Removed일 때만 정해진다.
    AbilityEffectRemoval removal = AbilityEffectRemoval::None;
};

} // namespace rocks
