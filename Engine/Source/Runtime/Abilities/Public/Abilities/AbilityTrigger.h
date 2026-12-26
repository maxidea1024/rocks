#pragma once

#include <Abilities/AbilityTriggerKind.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>

namespace rocks {

// 능력이 스스로 시작하는 까닭 하나다(UE FAbilityTriggerData — Docs/Design/Abilities 6.6절).
//
// 예: 맞았을 때 반격하는 능력은 {Event, Event.Hit}, 독에 걸린 동안 도는 능력은
// {TagPresent, State.Poisoned}다.
ROCKS_STRUCT()
struct AbilityTrigger {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Trigger") AbilityTriggerKind kind = AbilityTriggerKind::Event;
    ROCKS_PROPERTY(Edit, Category = "Trigger") tags::Tag tag;
};

} // namespace rocks
