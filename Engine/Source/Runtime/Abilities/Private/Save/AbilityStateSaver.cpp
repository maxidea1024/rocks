#include "AbilityStateSaver.h"

#include "../AbilitySystemState.h"
#include "../EffectQueryMatch.h"
#include "AbilitySavedValues.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Tags/TagValues.h>
#include <World/World.h>

namespace rocks::detail {

AbilityStateSaver::AbilityStateSaver(const AbilitySystemComponent& component,
                                     AbilitySystemState& state, const AbilitySaveOptions& options,
                                     Allocator& allocator) noexcept
    : component_(component), state_(state), options_(options), allocator_(&allocator),
      entries_(allocator), places_(allocator) {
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

Result<void> AbilityStateSaver::SaveEffect(const Entry& entry,
                                           AbilitySavedEffect& out) const noexcept {
    using Inhibition = ActiveEffect::Inhibition;
    const ActiveEffect& effect = *entry.effect;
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
    if (auto written = effect.Spec().SaveTo(component_, out); !written) {
        return written;
    }

    out.stacks = entry.stacks;
    return Result<void>::Success();
}

Result<void> AbilityStateSaver::ChooseEffects() noexcept {
    return state_.Effects().ForEach([&](const ActiveEffect& effect) noexcept {
        const auto wants = Wants(effect);
        if (!wants) {
            return Result<void>::Failure(wants.Error());
        }

        if (auto placed = places_.Insert(effect.serial, static_cast<uint32>(entries_.Size()));
            !placed) {
            return Result<void>::Failure(placed.Error());
        }

        return entries_.TryPushBack(Entry{&effect, effect.Spec().stackCount, wants.Value()});
    });
}

Result<void> AbilityStateSaver::LeaveOutLinked() noexcept {
    Array<uint32> leaving(*allocator_);
    if (auto reserved = leaving.TryReserve(entries_.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        if (!entries_[index].saved) {
            (void)leaving.TryPushBack(static_cast<uint32>(index));
        }
    }

    // 효과마다 한 번만 들어가므로 자리는 모자라지 않는다.
    for (usize next = 0; next < leaving.Size(); ++next) {
        for (const ActiveEffect::LinkedEffect& linked : entries_[leaving[next]].effect->linked) {
            const uint32* const place = places_.Find(linked.serial);
            if (place == nullptr || !entries_[*place].saved) {
                continue;
            }

            Entry& child = entries_[*place];
            child.stacks -= math::Min(child.stacks, linked.stacksToRemove);
            if (child.stacks == 0) {
                child.saved = false;
                (void)leaving.TryPushBack(*place);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AbilityStateSaver::SaveEffects(AbilitySaveState& out) noexcept {
    if (auto chosen = ChooseEffects(); !chosen) {
        return chosen;
    }

    if (auto left = LeaveOutLinked(); !left) {
        return left;
    }

    for (Entry& entry : entries_) {
        if (!entry.saved) {
            continue;
        }

        entry.place = static_cast<uint32>(out.effects.Size());
        AbilitySavedEffect made(*allocator_);
        if (auto filled = SaveEffect(entry, made); !filled) {
            return filled;
        }

        if (auto added = out.effects.TryPushBack(Move(made)); !added) {
            return added;
        }
    }

    for (const Entry& entry : entries_) {
        if (!entry.saved) {
            continue;
        }

        for (const ActiveEffect::LinkedEffect& linked : entry.effect->linked) {
            const uint32* const child = places_.Find(linked.serial);
            if (child == nullptr || !entries_[*child].saved) {
                continue;
            }

            if (auto added = out.effects[entry.place].linked.TryPushBack(
                    AbilitySavedLink{.effect = entries_[*child].place,
                                     .link = linked.link,
                                     .stacksToRemove = linked.stacksToRemove});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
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
