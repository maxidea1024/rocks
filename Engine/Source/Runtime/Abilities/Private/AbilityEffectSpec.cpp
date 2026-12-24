#include "EffectSpecAccess.h"
#include "EffectSpecState.h"

#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AbilityEffectSpec.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Tags/TagDictionary.h>

namespace rocks {

AbilityEffectSpec::AbilityEffectSpec(SharedPtr<detail::EffectSpecState>&& state,
                                     Allocator& allocator) noexcept
    : state_(Move(state)), allocator_(&allocator) {
}

AbilityEffectSpec::AbilityEffectSpec(AbilityEffectSpec&&) noexcept = default;
AbilityEffectSpec& AbilityEffectSpec::operator=(AbilityEffectSpec&&) noexcept = default;
AbilityEffectSpec::~AbilityEffectSpec() = default;

Result<AbilityEffectSpec> AbilityEffectSpec::TryClone() const noexcept {
    auto cloned = state_->TryClone(*allocator_);
    if (!cloned) {
        return Result<AbilityEffectSpec>::Failure(cloned.Error());
    }

    return Result<AbilityEffectSpec>::Success(AbilityEffectSpec(Move(cloned.Value()), *allocator_));
}

const AbilityEffectTemplate& AbilityEffectSpec::Effect() const noexcept {
    return state_->Effect();
}

float AbilityEffectSpec::Level() const noexcept {
    return state_->level;
}

Result<void> AbilityEffectSpec::SetLevel(float level) noexcept {
    if (!math::IsFinite(level)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    state_->level = level;
    return Result<void>::Success();
}

const AbilityEffectContext& AbilityEffectSpec::Context() const noexcept {
    return state_->context;
}

AbilityEffectContext& AbilityEffectSpec::Context() noexcept {
    return state_->context;
}

bool AbilityEffectSpec::IsKnownTag(tags::TagId tag) const noexcept {
    return tag.IsValid() && state_->Effects()->Dictionary().Contains(tag);
}

Result<void> AbilityEffectSpec::SetCallerValue(tags::TagId tag, float value) noexcept {
    return IsKnownTag(tag) && math::IsFinite(value)
               ? state_->SetCallerValue(tag, Name{}, value)
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> AbilityEffectSpec::SetCallerValue(Name name, float value) noexcept {
    return !name.IsNone() && math::IsFinite(value)
               ? state_->SetCallerValue(tags::TagId{}, name, value)
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Optional<float> AbilityEffectSpec::CallerValue(tags::TagId tag) const noexcept {
    const float* const value = tag.IsValid() ? state_->FindCallerValue(tag, Name{}) : nullptr;
    return value != nullptr ? Optional<float>(*value) : Optional<float>();
}

Optional<float> AbilityEffectSpec::CallerValue(Name name) const noexcept {
    const float* const value = state_->FindCallerValue(tags::TagId{}, name);
    return value != nullptr ? Optional<float>(*value) : Optional<float>();
}

Result<void> AbilityEffectSpec::SetDuration(float seconds) noexcept {
    if (state_->Effect().durationPolicy != EffectDurationPolicy::Timed) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (!math::IsFinite(seconds) || seconds < AbilityMinimumSeconds) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    state_->fixedDuration.Emplace(seconds);
    return Result<void>::Success();
}

Result<void> AbilityEffectSpec::SetStackCount(uint32 count) noexcept {
    if (count == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    state_->stackCount = count;
    return Result<void>::Success();
}

uint32 AbilityEffectSpec::StackCount() const noexcept {
    return state_->stackCount;
}

Result<void> AbilityEffectSpec::AddGrantedTag(tags::TagId tag) noexcept {
    if (!IsKnownTag(tag)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto added = state_->grantedTags.TryAdd(tag);
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

Result<void> AbilityEffectSpec::AddAssetTag(tags::TagId tag) noexcept {
    return IsKnownTag(tag) ? state_->AddAssetTag(tag)
                           : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
