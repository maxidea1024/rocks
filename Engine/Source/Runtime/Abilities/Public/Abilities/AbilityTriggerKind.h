#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 능력이 스스로 시작하는 까닭이다(UE EGameplayAbilityTriggerSource — Docs/Design/Abilities 6.6절).
ROCKS_ENUM(ScriptType)
enum class AbilityTriggerKind : uint8 {
    // 컴포넌트가 이 태그나 하위 태그의 이벤트를 받는다.
    Event,
    // 소유자가 없던 태그를 얻는다.
    TagAdded,
    // 소유자가 태그를 가진 동안이다. 얻으면 시작하고 잃으면 취소한다.
    TagPresent,
};

} // namespace rocks
