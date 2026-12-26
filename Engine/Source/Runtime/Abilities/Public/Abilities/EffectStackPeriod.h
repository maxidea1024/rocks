#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 쌓을 때 주기를 어떻게 하는지다(UE EGameplayEffectStackingPeriodPolicy —
// Docs/Design/Abilities 4.3절).
ROCKS_ENUM(ScriptType)
enum class EffectStackPeriod : uint8 {
    // 주기를 다시 센다.
    Restart,
    // 원래 박자를 지킨다.
    Keep,
};

} // namespace rocks
