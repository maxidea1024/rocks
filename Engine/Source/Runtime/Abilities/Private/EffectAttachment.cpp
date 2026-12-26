#include "EffectAttachment.h"

#include "AbilitySystemState.h"
#include "AttributeSolver.h"
#include "EffectContributionSource.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/EffectCalculationContext.h>
#include <Abilities/EffectDependency.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::detail {

EffectAttachment::EffectAttachment(AbilitySystemState& target,
                                   const SharedPtr<EffectSpecState>& spec, uint64 serial,
                                   Allocator& allocator) noexcept
    : target_(target), spec_(spec), serial_(serial), allocator_(&allocator), given_(allocator),
      reads_(allocator), dependencies_(allocator) {
}

EffectAttachment::~EffectAttachment() {
    ROCKS_ASSERT(reads_.IsEmpty() && dependencies_.IsEmpty());
}

bool EffectAttachment::Matches(usize modifier, const tags::TagIdSet* owned) const noexcept {
    const EffectModifierTemplate& data = spec_->Effect().modifiers[modifier];
    // 태그 사전이 없는 World의 대상은 태그가 없다. 그때는 잡은 대상의 태그도 비어 있다.
    return data.sourceTags.Matches(spec_->SourceTags()) &&
           data.targetTags.Matches(owned != nullptr ? *owned : spec_->TargetTags());
}

// --- 주기 ---

tags::TagId EffectAttachment::GrantedTag(usize index) const noexcept {
    const Span<const tags::TagId> own = spec_->Effect().grantedTags.Tags();
    return index < own.Size() ? own[index] : spec_->grantedTags.Tags()[index - own.Size()];
}

usize EffectAttachment::GrantedCount() const noexcept {
    return spec_->Effect().grantedTags.Count() + spec_->grantedTags.Count();
}

Result<void> EffectAttachment::GiveTags() noexcept {
    const usize count = GrantedCount();
    if (count == 0) {
        return Result<void>::Success();
    }

    TagCountMap* const counts = target_.Tags();
    if (counts == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    while (givenTags_ < count) {
        if (auto added = counts->TryAdd(GrantedTag(givenTags_), TagGrant::Effect); !added) {
            return added;
        }

        ++givenTags_;
    }

    return Result<void>::Success();
}

Result<void> EffectAttachment::GiveBlocks() noexcept {
    const tags::TagIdSet& blocked = spec_->Effect().blockedAbilities;
    if (blocked.IsEmpty()) {
        return Result<void>::Success();
    }

    auto added = target_.Abilities().BlockFromEffect(blocked);
    givenBlocks_ = added.IsOk();
    return added;
}

Result<void> EffectAttachment::GiveCues() noexcept {
    for (const EffectCueTemplate& cue : spec_->Effect().cues) {
        for (const tags::TagId tag : cue.tags.Tags()) {
            if (auto added = target_.Cues().TryAdd(tag); !added) {
                return added;
            }

            ++givenCues_;
        }
    }

    return Result<void>::Success();
}

void EffectAttachment::TakeCues() noexcept {
    for (const EffectCueTemplate& cue : spec_->Effect().cues) {
        for (const tags::TagId tag : cue.tags.Tags()) {
            if (givenCues_ == 0) {
                return;
            }

            target_.Cues().Remove(tag);
            --givenCues_;
        }
    }
}

Result<void> EffectAttachment::Watch() noexcept {
    return spec_->ForEachModifierInput([this](AttributeNode& node) noexcept {
        if (reads_.Contains(&node)) {
            return Result<void>::Success();
        }

        if (auto reserved = reads_.TryReserve(reads_.Size() + 1); !reserved) {
            return reserved;
        }

        if (auto watched = node.dependents.TryPushBack(this); !watched) {
            return watched;
        }

        return reads_.TryPushBack(&node);
    });
}

Result<void> EffectAttachment::WatchDependencies() noexcept {
    const EffectCalculationContext context(target_, *spec_, spec_->Captured());
    // 여러 변경이 같은 것에 기대도 알림은 한 번이면 된다.
    Array<const EffectDependency*> watched(*allocator_);
    for (const EffectModifierTemplate& modifier : spec_->Effect().modifiers) {
        const auto* const made = modifier.magnitude.TryGet<CalculatedMagnitudeTemplate>();
        EffectDependency* dependency = nullptr;
        if (made != nullptr) {
            const AttributeSolver::Calculation calculating;
            dependency = made->calculation->DependsOn(context);
        }

        if (dependency == nullptr || watched.Contains(dependency)) {
            continue;
        }

        if (auto added = watched.TryPushBack(dependency); !added) {
            return added;
        }

        auto watch = dependency->Watch(target_.Effects(), serial_);
        if (!watch) {
            return Result<void>::Failure(watch.Error());
        }

        if (auto added = dependencies_.TryPushBack(Move(watch.Value())); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> EffectAttachment::GiveModifiers(const EffectAttachment* before) noexcept {
    const Array<EffectModifierTemplate>& modifiers = spec_->Effect().modifiers;
    AttributeTable& attributes = target_.Attributes();
    const TagCountMap* const counts = target_.Tags();
    for (usize index = 0; index < modifiers.Size(); ++index) {
        const EffectSpecState::ModifierValue& value = spec_->Modifiers()[index];
        if (given_[index].node != nullptr || !value.known) {
            continue;
        }

        const EffectModifierTemplate& modifier = modifiers[index];
        auto node = attributes.FindOrAdd(modifier.attribute);
        if (!node) {
            return Result<void>::Failure(node.Error());
        }

        AttributeAggregate::Contribution contribution;
        contribution.op = modifier.op;
        contribution.channel = modifier.channel;
        contribution.active = Matches(index, counts != nullptr ? &counts->Owned() : nullptr);
        contribution.magnitude = value.stacked;
        contribution.modifier = &modifier;
        contribution.source = source_;
        const bool replaces = before != nullptr && index < before->given_.Size() &&
                              before->given_[index].node == node.Value();
        auto added = attributes.AddContribution(*node.Value(), contribution,
                                                replaces ? before->given_[index].id : 0);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        given_[index] = Given{node.Value(), added.Value(), contribution.active};
    }

    return Result<void>::Success();
}

Result<void> EffectAttachment::Give(const EffectAttachment* before) noexcept {
    auto given = GiveTags();
    if (given) {
        given = GiveBlocks();
    }

    if (given) {
        given = GiveCues();
    }

    if (given && !spec_->Effect().HasPeriod() && !spec_->Effect().modifiers.IsEmpty()) {
        given = given_.TryResize(spec_->Effect().modifiers.Size());
        if (given && !source_) {
            auto source = spec_->MakeContributionSource(*allocator_);
            given = source ? Result<void>::Success() : Result<void>::Failure(source.Error());
            source_ = source ? Move(source.Value()) : SharedPtr<const EffectContributionSource>{};
        }

        if (given) {
            given = Watch();
        }

        if (given) {
            given = WatchDependencies();
        }

        if (given) {
            given = GiveModifiers(before);
        }
    }

    if (!given) {
        Take();
    }

    return given;
}

void EffectAttachment::Take() noexcept {
    for (Given& given : given_) {
        if (given.node != nullptr) {
            target_.Attributes().RemoveContribution(*given.node, given.id);
            given = {};
        }
    }

    while (givenTags_ > 0) {
        --givenTags_;
        (void)target_.Tags()->Remove(GrantedTag(givenTags_), TagGrant::Effect);
    }

    if (givenBlocks_) {
        givenBlocks_ = false;
        target_.Abilities().UnblockFromEffect(spec_->Effect().blockedAbilities);
    }

    TakeCues();
    Release();
}

void EffectAttachment::Release() noexcept {
    for (AttributeNode* const node : reads_) {
        for (usize index = 0; index < node->dependents.Size(); ++index) {
            if (node->dependents[index] == this) {
                (void)node->dependents.TryRemoveAt(index);
                break;
            }
        }
    }

    reads_.Clear();
    dependencies_.Clear();
}

// --- 크기 ---

Result<void> EffectAttachment::Recalculate() noexcept {
    auto calculated = spec_->CalculateModifiers(target_, !failing_);
    failing_ = !calculated;
    return calculated;
}

void EffectAttachment::Push() noexcept {
    for (usize index = 0; index < given_.Size(); ++index) {
        const EffectSpecState::ModifierValue& value = spec_->Modifiers()[index];
        // 묶음이 떨어진 동안 셈하지 못한 변경은 앞의 크기를 지킨다.
        if (given_[index].node != nullptr && value.known) {
            target_.Attributes().UpdateContribution(*given_[index].node, given_[index].id,
                                                    value.stacked, given_[index].active);
        }
    }
}

usize EffectAttachment::CountUngiven(bool known) const noexcept {
    usize count = 0;
    for (usize index = 0; index < given_.Size(); ++index) {
        count += given_[index].node == nullptr && (!known || spec_->Modifiers()[index].known);
    }

    return count;
}

bool EffectAttachment::ReportGiven(const Result<void>& given, usize before) const noexcept {
    if (!given) {
        Log::Error(LogAbilities,
                   "Ability Effect ({Asset}) could not start to change a new attribute: {Error}",
                   spec_->Effect().name, ErrorCodeName(given.Error()));
    }

    return CountUngiven(false) != before;
}

bool EffectAttachment::GiveKnown() noexcept {
    if (CountUngiven(true) == 0) {
        return false;
    }

    const usize before = CountUngiven(false);
    auto given = Watch();
    if (given) {
        given = GiveModifiers(nullptr);
    }

    return ReportGiven(given, before);
}

bool EffectAttachment::AddMissing() noexcept {
    if (given_.IsEmpty()) {
        // 주기 효과는 실행할 때마다 다시 잡는다.
        return false;
    }

    // 게임이 짠 계산은 없는 수치를 다른 값으로 갈음하기도 한다. 그래서 모두 붙어 있어도 본다.
    const usize before = CountUngiven(false);
    const usize missing = spec_->CountMissingTargets();
    auto added = spec_->RecaptureMissing(target_);
    const bool captured = spec_->CountMissingTargets() != missing;
    if (added && before == 0 && !captured) {
        return false;
    }

    // 지금 셈하지 못해도 끈은 건다. 읽는 수치가 바뀌면 다시 셈한다.
    if (added) {
        added = Watch();
    }

    if (added) {
        added = Recalculate();
        if (!added && added.Error() == ErrorCode::InvalidArgument) {
            // 까닭은 로그에 있다.
            return false;
        }
    }

    if (added) {
        Push();
        added = GiveModifiers(nullptr);
    }

    return ReportGiven(added, before) || captured;
}

void EffectAttachment::RefreshConditions(const tags::TagIdSet& owned) noexcept {
    for (usize index = 0; index < given_.Size(); ++index) {
        Given& given = given_[index];
        if (given.node == nullptr || spec_->Effect().modifiers[index].targetTags.IsEmpty()) {
            continue;
        }

        const bool active = Matches(index, &owned);
        if (active != given.active) {
            given.active = active;
            target_.Attributes().SetContributionActive(*given.node, given.id, active);
        }
    }
}

// --- IAttributeDependent ---

Result<void> EffectAttachment::CollectOutputs(Array<AttributeNode*>& out) const noexcept {
    for (const Given& given : given_) {
        if (given.node == nullptr) {
            continue;
        }

        if (auto pushed = out.TryPushBack(given.node); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void EffectAttachment::Refresh() noexcept {
    // 셈하지 못하면 앞의 크기를 지킨다. 까닭은 로그에 있고, 붙일 때 자리를 잡아 두어 할당 실패는
    // 없다.
    if (!Recalculate()) {
        return;
    }

    Push();
    if (CountUngiven(true) != 0) {
        // 붙이기는 할당하므로 다시 세기가 끝난 뒤에 한다.
        target_.Effects().GiveLater();
    }
}

Result<void> EffectAttachment::Describe(StringBuilderBase& out) const noexcept {
    return out.TryAppendFormat("Ability Effect ({})", spec_->Effect().name);
}

} // namespace rocks::detail
