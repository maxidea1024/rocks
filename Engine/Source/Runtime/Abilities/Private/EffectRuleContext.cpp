#include "AbilitySystemState.h"
#include "EffectSpecState.h"

#include <Abilities/EffectRuleContext.h>

namespace rocks {

AbilitySystemComponent& EffectRuleContext::Target() const noexcept {
    return owner_.Component();
}

const tags::TagIdSet& EffectRuleContext::TargetTags() const noexcept {
    // 태그 사전이 없는 World면 적용할 때 잡은 빈 집합이다.
    const detail::TagCountMap* const tags = owner_.Tags();
    return tags != nullptr ? tags->Owned() : spec_.TargetTags();
}

float EffectRuleContext::RandomFloat() const noexcept {
    return owner_.Random().NextFloat01();
}

bool EffectRuleContext::IsInhibited() const noexcept {
    const detail::ActiveEffect* const effect =
        effect_.IsNull() ? nullptr : owner_.Effects().Find(effect_.serial);
    return effect != nullptr && effect->IsInhibited();
}

Result<void> EffectRuleContext::SetInhibited(bool inhibited) const noexcept {
    return effect_.IsNull() ? Result<void>::Failure(ErrorCode::Unsupported)
                            : owner_.Effects().SetInhibited(effect_.serial, inhibited);
}

} // namespace rocks
