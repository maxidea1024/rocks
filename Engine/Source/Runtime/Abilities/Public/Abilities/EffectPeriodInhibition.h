#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 억제됐던 주기 효과가 풀릴 때 주기를 어떻게 하는지다(UE
// EGameplayEffectPeriodInhibitionRemovedPolicy — Docs/Design/Abilities 4.4절).
ROCKS_ENUM(ScriptType)
enum class EffectPeriodInhibition : uint8 {
    // 원래 박자를 지킨다.
    Continue,
    // 풀린 때부터 주기를 다시 센다.
    Restart,
    // 바로 한 번 실행하고 주기를 다시 센다.
    ExecuteAndRestart,
};

} // namespace rocks
