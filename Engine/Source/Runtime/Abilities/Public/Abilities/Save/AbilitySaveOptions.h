#pragma once

namespace rocks {

struct AbilityEffectQuery;

// AbilitySystemComponent::SaveState가 무엇을 담을지다(Docs/Design/Abilities 10.2절).
struct AbilitySaveOptions {
    // 이 질의에 맞는 효과만 담는다. null이면 모두다. 부르는 동안만 읽는다.
    const AbilityEffectQuery* effects = nullptr;
};

} // namespace rocks
