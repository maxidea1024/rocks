#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// EffectCancelAbilities가 능력을 취소하는 때다(UE ECancelAbilityTagsGameplayEffectComponentMode —
// Docs/Design/Abilities 5.9절).
ROCKS_ENUM(ScriptType)
enum class EffectCancelWhen : uint8 {
    // 효과를 적용할 때마다. 쌓을 때도다.
    Applied,
    // 즉시 효과나 주기 효과가 실행할 때마다.
    Executed,
};

} // namespace rocks
