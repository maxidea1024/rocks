#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과가 얼마나 붙어 있는지다(UE EGameplayEffectDurationType — Docs/Design/Abilities 3.1절).
ROCKS_ENUM(ScriptType)
enum class EffectDurationPolicy : uint8 {
    // 붙지 않고 바탕값을 바로 바꾼다. 예: 피해.
    Instant,
    // 정한 시간 동안 붙어 있다. 예: 10초 동안 공격력이 오른다.
    Timed,
    // 지울 때까지 붙어 있다. 예: 장비가 주는 방어력.
    Infinite,
};

} // namespace rocks
