#include "AbilityStateSaver.h"

#include "../AbilitySystemState.h"
#include "../EffectQueryMatch.h"
#include "AbilitySavedValues.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Tags/TagValues.h>
#include <World/World.h>

namespace rocks::detail {

AbilityStateSaver::AbilityStateSaver(const AbilitySystemComponent& component,
                                     AbilitySystemState& state, const AbilitySaveOptions& options,
                                     Allocator& allocator) noexcept
    : component_(component), state_(state), options_(options), allocator_(&allocator) {
}

Result<void> AbilityStateSaver::Check() const noexcept {
    // hook 안에서는 수치가 반만 바뀌어 있고, 복구하는 가운데는 상태가 섞여 있다.
    if (state_.Attributes().IsInHook() || state_.IsRestoring()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!state_.Abilities().HasBegun()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const TagCountMap* const counts = state_.Tags();
    return options_.effects != nullptr &&
                   ReadsOtherDictionary(*options_.effects,
                                        counts != nullptr ? &counts->Dictionary() : nullptr)
               ? Result<void>::Failure(ErrorCode::InvalidArgument)
               : Result<void>::Success();
}

Result<AbilitySaveState> AbilityStateSaver::Run() noexcept {
    using Saved = Result<AbilitySaveState>;
    if (auto checked = Check(); !checked) {
        return Saved::Failure(checked.Error());
    }

    AbilitySaveState out(*allocator_);
    if (auto saved = SaveAttributes(out); !saved) {
        return Saved::Failure(saved.Error());
    }

    if (auto saved = SaveTags(out); !saved) {
        return Saved::Failure(saved.Error());
    }

    if (auto saved = SaveEffects(out); !saved) {
        return Saved::Failure(saved.Error());
    }

    if (auto saved = SaveAbilities(out); !saved) {
        return Saved::Failure(saved.Error());
    }

    if (effectsWithoutAsset_ != 0 || abilitiesWithoutAsset_ != 0) {
        Log::Warning(LogAbilities,
                     "The saved ability state of actor {Owner} leaves out {Effects} effects and "
                     "{Abilities} abilities that were not made from an asset",
                     component_.GetWorld().GetEntityId(component_.GetOwner()), effectsWithoutAsset_,
                     abilitiesWithoutAsset_);
    }

    return Saved::Success(Move(out));
}

Result<void> AbilityStateSaver::SaveAttributes(AbilitySaveState& out) const noexcept {
    return state_.Attributes().ForEachValue([&](const AttributeNode& node) noexcept {
        return out.attributes.TryPushBack(
            AbilitySavedAttribute{.attribute = node.key.field, .baseValue = node.value.baseValue});
    });
}

Result<void> AbilityStateSaver::SaveTags(AbilitySaveState& out) const noexcept {
    const TagCountMap* const counts = state_.Tags();
    if (counts == nullptr) {
        return Result<void>::Success();
    }

    for (const tags::TagId tag : counts->Owned().Tags()) {
        const uint32 count = counts->GrantedCount(tag, TagGrant::Loose);
        if (count == 0) {
            continue;
        }

        if (auto added = out.tags.TryPushBack(
                AbilitySavedTag{.tag = tags::FromTagId(counts->Dictionary(), tag), .count = count});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// --- 효과 ---

Result<bool> AbilityStateSaver::Wants(const ActiveEffect& effect) noexcept {
    const AbilityEffectTemplate& data = effect.Spec().Effect();
    if (!data.savable || state_.TagEffects().Owns(effect.serial)) {
        return Result<bool>::Success(false);
    }

    if (options_.effects != nullptr) {
        auto matches = MatchesQuery(*options_.effects, effect.Spec(),
                                    state_.Effects().HandleOf(effect), *allocator_);
        if (!matches || !matches.Value()) {
            return matches;
        }
    }

    effectsWithoutAsset_ += data.asset.IsNull() ? 1u : 0u;
    return Result<bool>::Success(!data.asset.IsNull());
}

Result<void> AbilityStateSaver::SaveEffect(const ActiveEffect& effect,
                                           AbilitySavedEffect& out) const noexcept {
    using Inhibition = ActiveEffect::Inhibition;
    const double now = state_.Effects().Now();
    out.effect.asset = effect.Spec().Effect().asset;
    out.elapsed = now - effect.start;
    out.hasDuration = effect.HasDuration();
    out.duration = effect.duration;
    out.fullDuration = effect.fullDuration;
    out.hasPeriod = effect.HasPeriod();
    if (out.hasPeriod) {
        out.period = effect.period;
        out.untilPeriod = math::Max(effect.NextPeriodTime() - now, 0.0);
    }

    out.inhibitedByTags = effect.IsInhibitedBy(Inhibition::Conditions);
    out.inhibitedByRule = effect.IsInhibitedBy(Inhibition::Rule);
    out.released = effect.released;
    out.executesWhenReleased = effect.executesWhenReleased;
    return effect.Spec().SaveTo(component_, out);
}

Result<void> AbilityStateSaver::SaveEffects(AbilitySaveState& out) noexcept {
    // 효과의 번호에서 저장한 자리를 찾는다.
    HashMap<uint64, uint32> places(*allocator_);
    if (auto saved = state_.Effects().ForEach([&](const ActiveEffect& effect) noexcept {
            const auto wants = Wants(effect);
            if (!wants || !wants.Value()) {
                return wants ? Result<void>::Success() : Result<void>::Failure(wants.Error());
            }

            if (auto placed = places.Insert(effect.serial, static_cast<uint32>(out.effects.Size()));
                !placed) {
                return Result<void>::Failure(placed.Error());
            }

            AbilitySavedEffect made(*allocator_);
            if (auto filled = SaveEffect(effect, made); !filled) {
                return filled;
            }

            return out.effects.TryPushBack(Move(made));
        });
        !saved) {
        return saved;
    }

    return state_.Effects().ForEach([&](const ActiveEffect& effect) noexcept {
        const uint32* const owner = places.Find(effect.serial);
        if (owner == nullptr) {
            return Result<void>::Success();
        }

        for (const ActiveEffect::LinkedEffect& linked : effect.linked) {
            const uint32* const child = places.Find(linked.serial);
            if (child == nullptr) {
                continue;
            }

            if (auto added = out.effects[*owner].linked.TryPushBack(
                    AbilitySavedLink{.effect = *child,
                                     .link = linked.link,
                                     .stacksToRemove = linked.stacksToRemove});
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    });
}

// --- 능력 ---

Result<void> AbilityStateSaver::SaveAbilities(AbilitySaveState& out) noexcept {
    return state_.Abilities().ForEachKept([&](const AbilityGrant& grant) noexcept {
        // 효과가 준 능력은 그 효과가 다시 준다. 효과만 떨어지고 남은 것은 저장한다.
        if (grant.effectSerial != 0 && state_.Effects().Find(grant.effectSerial) != nullptr) {
            return Result<void>::Success();
        }

        if (grant.asset.IsNull()) {
            ++abilitiesWithoutAsset_;
            return Result<void>::Success();
        }

        const tags::TagDictionary& dictionary = grant.tags.Dictionary();
        AbilitySavedAbility saved(*allocator_);
        saved.definition.asset = grant.asset;
        saved.level = grant.level;
        saved.inputTag = tags::FromTagId(dictionary, grant.inputTag);
        saved.removeAfterActivation = grant.removeAfterActivation;
        for (const tags::TagId tag : grant.tags.Tags()) {
            // 정의의 태그는 정의가 다시 준다.
            if (grant.knowsTags && grant.Definition().abilityTags.HasExact(tag)) {
                continue;
            }

            if (auto added = saved.dynamicTags.tags.TryPushBack(tags::FromTagId(dictionary, tag));
                !added) {
                return added;
            }
        }

        if (auto written =
                AbilitySavedValues::SaveObject(component_, grant.sourceObject, saved.sourceObject);
            !written) {
            return written;
        }

        if (auto written = AbilitySavedValues::SaveCallerValues(
                component_, dictionary, grant.callerValues.View(), *allocator_, saved.callerValues);
            !written) {
            return written;
        }

        return out.abilities.TryPushBack(Move(saved));
    });
}

} // namespace rocks::detail
