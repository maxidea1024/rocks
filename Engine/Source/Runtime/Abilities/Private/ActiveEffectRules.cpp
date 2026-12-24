// ActiveEffectList의 규칙과 억제 부분이다(Docs/Design/Abilities 5.1–5.3절). 적용·일정·실행은
// ActiveEffectList.cpp에 있다.

#include "AbilitySystemState.h"
#include "ActiveEffectList.h"

#include <Abilities/AbilitiesLog.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::detail {

namespace {

// 고리를 이미 알린 효과의 ActiveEffect::flips다.
constexpr uint32 LoopReported = NumericLimits<uint32>::Max();

void ReportNotGivenBack(const ActiveEffect& effect, ErrorCode error) noexcept {
    Log::Error(LogAbilities, "Ability Effect ({Asset}) stays inhibited: {Error}",
               effect.Spec().Effect().name, ErrorCodeName(error));
}

} // namespace

// --- 받기 ---

bool ActiveEffectList::AllowsApplication(const SharedPtr<EffectSpecState>& spec) noexcept {
    const AbilityEffectTemplate& data = spec->Effect();
    const tags::TagIdSet& target = spec->TargetTags();
    if (!data.applicationTags.Matches(target) ||
        (!data.removalTags.IsEmpty() && data.removalTags.Matches(target))) {
        return false;
    }

    if (data.chance.HasValue()) {
        // 1 이상이면 난수를 쓰지 않는다. 난수는 1보다 작다.
        const float chance = data.chance.Value().At(spec->level);
        if (!(chance >= 1.0f || (chance > 0.0f && owner_.Random().NextFloat01() < chance))) {
            return false;
        }
    }

    const EffectRuleCalls calls{owner_, spec, {}, {}};
    if (!calls.MeetsConditions()) {
        return false;
    }

    bool allowed = true;
    calls.ForEach([&](const EffectRuntimeRule& rule, EffectRuleContext& context) noexcept {
        allowed = !closing_ && rule.CanApply(context);
        return allowed;
    });
    return allowed;
}

// --- 규칙의 시작 ---

EffectRuleCalls ActiveEffectList::RulesOf(const ActiveEffect& effect) noexcept {
    return EffectRuleCalls{owner_, effect.attachment->Spec(), effect.ruleStates, HandleOf(effect)};
}

bool ActiveEffectList::AttachRules(const ActiveEffect& effect) noexcept {
    bool allowed = true;
    RulesOf(effect).ForEach(
        [&](const EffectRuntimeRule& rule, EffectRuleContext& context) noexcept {
            if (!effect.removed) {
                allowed = rule.OnAttached(context) && allowed;
            }

            return !effect.removed;
        });
    return allowed;
}

Result<void> ActiveEffectList::StartRules(ActiveEffect& effect) noexcept {
    if (effect.removed || !effect.IsInhibitedBy(Inhibition::Attaching)) {
        return Result<void>::Success();
    }

    const bool allowed = AttachRules(effect);
    if (effect.removed) {
        return Result<void>::Success();
    }

    effect.inhibitedBy = effect.InhibitedByWith(Inhibition::Rule, !allowed);
    auto released = ChangeInhibition(effect, Inhibition::Attaching, false);
    if (!released) {
        RemoveAll(effect, AbilityEffectRemoval::Removed);
    }

    return released;
}

void ActiveEffectList::RestartRules(ActiveEffect& effect, const EffectRuleCalls& before) noexcept {
    before.ForEach([](const EffectRuntimeRule& rule, EffectRuleContext& context) noexcept {
        rule.OnRemoved(context, AbilityEffectRemoval::Reloaded);
        return true;
    });
    const bool allowed = AttachRules(effect);
    if (effect.removed) {
        return;
    }

    if (auto changed = ChangeInhibition(effect, Inhibition::Rule, !allowed); !changed) {
        ReportNotGivenBack(effect, changed.Error());
    }
}

// --- 억제 ---

Result<void> ActiveEffectList::SetInhibited(uint64 serial, bool inhibited,
                                            Inhibition cause) noexcept {
    const Change change(*this, serial);
    const auto found = change.Effect();
    return found ? ChangeInhibition(*found.Value(), cause, inhibited)
                 : Result<void>::Failure(found.Error());
}

Result<void> ActiveEffectList::GiveBack(ActiveEffect& effect) noexcept {
    if (auto captured = effect.Spec().RecaptureMissing(owner_); !captured) {
        return captured;
    }

    // 셈하지 못하면 앞의 크기로 다시 준다.
    if (auto calculated = effect.attachment->Recalculate();
        !calculated && calculated.Error() != ErrorCode::InvalidArgument) {
        return calculated;
    }

    return effect.attachment->Give(nullptr);
}

Result<void> ActiveEffectList::ChangeInhibition(ActiveEffect& effect, Inhibition cause,
                                                bool inhibited) noexcept {
    const uint8 next = effect.InhibitedByWith(cause, inhibited);
    if ((next != 0) == effect.IsInhibited()) {
        effect.inhibitedBy = next;
        return Result<void>::Success();
    }

    bool executes = false;
    if (next != 0) {
        effect.attachment->Take();
        effect.inhibitedBy = next;
        owner_.Cues().Finish(effect.Spec());
    } else {
        if (auto given = GiveBack(effect); !given) {
            return given;
        }

        effect.inhibitedBy = next;
        executes = effect.executesWhenReleased;
        effect.executesWhenReleased = false;
        const EffectPeriodInhibition policy = effect.Spec().Effect().periodInhibition;
        if (effect.HasPeriod() && effect.released && policy != EffectPeriodInhibition::Continue) {
            RestartPeriod(effect);
            executes = executes || policy == EffectPeriodInhibition::ExecuteAndRestart;
        }

        effect.released = true;
        owner_.Cues().Start(effect.Spec(), true);
    }

    Settle();
    // 붙는 가운데의 풀림은 붙이기의 일부다. 아직 Applied도 알리지 않았다.
    if (cause != Inhibition::Attaching) {
        RulesOf(effect).ForEach(
            [&](const EffectRuntimeRule& rule, EffectRuleContext& context) noexcept {
                // 앞의 규칙이 억제를 다시 바꿨으면 그쪽이 모두에게 알렸다.
                const bool current = !effect.removed && effect.IsInhibited() == (next != 0);
                if (current) {
                    rule.OnInhibitionChanged(context, next != 0);
                }

                return current;
            });
        Raise(AbilityEffectEventKind::InhibitionChanged, effect);
    }

    if (executes && !effect.removed && !effect.IsInhibited()) {
        ExecutePeriodic(effect);
    }

    return Result<void>::Success();
}

// --- 태그 조건 ---

void ActiveEffectList::ReviewConditions(uint32& passes) noexcept {
    const TagCountMap* const counts = owner_.Tags();
    if (counts == nullptr || (counts->Revision() == reviewedRevision_ && !reviewsAgain_)) {
        return;
    }

    const Lock lock(*this);
    for (const UniquePtr<ActiveEffect>& effect : effects_) {
        effect->flips = 0;
    }

    while (passes != 0 && !closing_ && (counts->Revision() != reviewedRevision_ || reviewsAgain_)) {
        --passes;
        reviewedRevision_ = counts->Revision();
        reviewsAgain_ = false;
        // 보는 동안 게임 코드가 효과를 더 붙일 수 있다.
        for (usize index = 0; index < effects_.Size() && !closing_; ++index) {
            ReviewEffect(*effects_[index]);
        }
    }

    if (passes == 0) {
        // 고리다. 부른 쪽이 알린다.
        reviewedRevision_ = counts->Revision();
        reviewsAgain_ = false;
    }
}

void ActiveEffectList::ReviewEffect(ActiveEffect& effect) noexcept {
    const AbilityEffectTemplate& data = effect.Spec().Effect();
    if (effect.removed) {
        return;
    }

    const tags::TagIdSet& owned = owner_.Tags()->Owned();
    if (!data.removalTags.IsEmpty() && data.removalTags.Matches(owned)) {
        RemoveAll(effect, AbilityEffectRemoval::TagConditions);
        return;
    }

    const bool inhibited = !data.ongoingTags.Matches(owned);
    if (inhibited == effect.IsInhibitedBy(Inhibition::Conditions)) {
        return;
    }

    if (effect.flips >= MaxFlips && !inhibited) {
        // 풀지 않고 두면 억제된 채라, 이번 보기에서는 더 바뀌지 않는다.
        if (effect.flips != LoopReported) {
            Log::Error(LogAbilities,
                       "Ability Effect ({Asset}) stays inhibited: its tag conditions changed more "
                       "than {Limit} times in a row",
                       data.name, MaxFlips);
            effect.flips = LoopReported;
        }

        return;
    }

    ++effect.flips;
    if (auto changed = ChangeInhibition(effect, Inhibition::Conditions, inhibited); !changed) {
        ReportNotGivenBack(effect, changed.Error());
    }
}

} // namespace rocks::detail
