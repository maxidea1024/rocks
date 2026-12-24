#include "AbilitySystemState.h"
#include "EffectSpecState.h"

#include <Abilities/EffectRuleContext.h>

namespace rocks {

namespace {

Optional<float> CopyCallerValue(const float* value) noexcept {
    return value != nullptr ? Optional<float>(*value) : Optional<float>{};
}

} // namespace

AbilitySystemComponent& EffectRuleContext::Target() const noexcept {
    return owner_.Component();
}

const AbilityEffectTemplate& EffectRuleContext::Data() const noexcept {
    return spec_.Effect();
}

const AbilityEffectContext& EffectRuleContext::Context() const noexcept {
    return spec_.context;
}

float EffectRuleContext::Level() const noexcept {
    return spec_.level;
}

uint32 EffectRuleContext::StackCount() const noexcept {
    return spec_.stackCount;
}

const tags::TagIdSet& EffectRuleContext::SourceTags() const noexcept {
    return spec_.SourceTags();
}

const tags::TagIdSet& EffectRuleContext::TargetTags() const noexcept {
    // 태그 사전이 없는 World면 적용할 때 잡은 빈 집합이다.
    const detail::TagCountMap* const tags = owner_.Tags();
    return tags != nullptr ? tags->Owned() : spec_.TargetTags();
}

Optional<float> EffectRuleContext::CallerValue(tags::TagId tag) const noexcept {
    return CopyCallerValue(spec_.FindCallerValue(tag, Name{}));
}

Optional<float> EffectRuleContext::CallerValue(Name name) const noexcept {
    return CopyCallerValue(spec_.FindCallerValue(tags::TagId{}, name));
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
