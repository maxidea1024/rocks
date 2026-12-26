#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과가 떨어지거나 억제될 때 그 효과가 준 능력을 어떻게 하는지다(UE
// EGameplayEffectGrantedAbilityRemovePolicy — Docs/Design/Abilities 5.9절).
ROCKS_ENUM(ScriptType)
enum class EffectAbilityRemoval : uint8 {
    // 돌고 있으면 취소하고 바로 뺀다.
    Cancel,
    // 돌고 있으면 끝난 뒤에 뺀다. 그동안 새로 시작하지 않는다.
    WhenEnded,
    // 그대로 둔다. 빼려면 AbilitySystemComponent::RemoveAbility를 부른다.
    Keep,
};

} // namespace rocks
