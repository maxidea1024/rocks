#pragma once

#include <Abilities/AbilityCueEvent.h>
#include <Abilities/AbilityCueParameters.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>

namespace rocks {

struct AbilityEffectContext;

namespace tags {
class TagIdSet;
} // namespace tags

// IAbilityCueSink가 받는 신호 하나다(Docs/Design/Abilities 8.3절). 참조와 포인터는 부르는 동안만
// 유효하다. 나중에 재생하려면 베껴 둔다.
struct AbilityCueNotice {
    AbilityCueEvent event = AbilityCueEvent::Executed;
    tags::TagId tag{};
    // 신호를 받은 AbilitySystemComponent와 그 몸 Actor다. 몸이 사라졌으면 null이다.
    ObjectHandle component{};
    ObjectHandle target{};
    const AbilityCueParameters& parameters;
    // 효과가 보낸 것이면 그 문맥과, 효과를 잡은 때의 원본·대상 태그다. 코드가 보냈으면 null이다.
    const AbilityEffectContext* context = nullptr;
    const tags::TagIdSet* sourceTags = nullptr;
    const tags::TagIdSet* targetTags = nullptr;
};

} // namespace rocks
