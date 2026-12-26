#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 쌓을 때 기간을 어떻게 하는지다(UE EGameplayEffectStackingDurationPolicy —
// Docs/Design/Abilities 4.3절).
ROCKS_ENUM(ScriptType)
enum class EffectStackDuration : uint8 {
    // 처음부터 다시 센다.
    Refresh,
    // 남은 시간 그대로 둔다.
    Keep,
    // 남은 시간에 새 기간을 더한다.
    Extend,
};

} // namespace rocks
