#pragma once

#include <Core/Containers/Span.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>

namespace rocks {

// 능력을 줄 때 정하는 것이다(UE FGameplayAbilitySpec의 칸 — Docs/Design/Abilities 6.3절).
struct AbilityGrantOptions {
    // 능력을 준 물건이다. 예: 무기. 능력은 Ability::SourceObject로 본다.
    ObjectHandle sourceObject{};
    // 이번에 준 능력에만 더하는 태그다. 정의의 abilityTags와 함께 본다. 부르는 동안만 읽는다.
    Span<const tags::TagId> dynamicTags{};
    // 한 번 돌고 끝나면 뺀다. 도는 동안에는 정의의 retrigger와 상관없이 또 시작하지 않는다.
    bool removeAfterActivation = false;
    // 능력이 듣는 입력이다(Docs/Design/Abilities 6.7절). 비면 입력을 듣지 않는다. 받은 뒤에는
    // AbilitySystemComponent::SetAbilityInputTag로 바꾼다.
    tags::TagId inputTag{};
};

} // namespace rocks
