// ActiveEffectList의 규칙과 억제 부분이다(Docs/Design/Abilities 5.1–5.3절). 적용·일정·실행은
// ActiveEffectList.cpp에 있다.

#include "AbilitySystemState.h"
#include "ActiveEffectList.h"

#include <Abilities/AbilitiesLog.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::detail {

namespace {

// 이번 보기에서는 더 풀지 않을 효과의 ActiveEffect::flips다. 까닭은 이미 알렸다.
constexpr uint32 StaysInhibited = NumericLimits<uint32>::Max();

// 받은 능력의 번호는 1부터다.
constexpr uint64 NoAbility = 0;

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

    bool allowed = true;
    const EffectRuleCalls calls{owner_, spec, {}, {}};
    calls.ForEachCondition(
        [&](const EffectRuntimeCondition& condition, EffectRuleContext& context) noexcept {
            allowed = !closing_ && condition.IsMet(context);
            return allowed;
        });
    if (!allowed) {
        return false;
    }

    calls.ForEach([&](const EffectRuntimeRule& rule, EffectRuleContext& context) noexcept {
        allowed = !closing_ && rule.CanApply(context);
        return allowed;
    });
    return allowed;
}

// --- 규칙의 시작 ---

EffectRuleCalls ActiveEffectList::RulesOf(const ActiveEffect& effect) noexcept {
    return EffectRuleCalls{owner_, effect.attachment->Spec(), effect.rules, HandleOf(effect)};
}

bool ActiveEffectList::AttachRules(const ActiveEffect& effect, bool restored) noexcept {
    bool allowed = true;
    EffectRuleCalls calls = RulesOf(effect);
    calls.restored = restored;
    calls.ForEachEntry([&](const EffectRuntimeRule& rule, EffectRuleContext& context,
                           AttachedRules::Entry& entry) noexcept {
        if (!effect.removed) {
            entry.attached = true;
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

    const bool allowed = AttachRules(effect, false);
    if (effect.removed) {
        return Result<void>::Success();
    }

    effect.inhibitedBy = effect.InhibitedByWith(Inhibition::Rule, !allowed);
    auto released = ChangeInhibition(effect, Inhibition::Attaching, false);
    if (!released) {
        Undo(effect);
    }

    return released;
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
        // 붙는 가운데면 미룬 실행도 붙이기가 한다.
        if (cause != Inhibition::Attaching) {
            executes = effect.executesWhenReleased;
            effect.executesWhenReleased = false;
        }

        const EffectPeriodInhibition policy = effect.Spec().Effect().periodInhibition;
        if (effect.HasPeriod() && effect.released && policy != EffectPeriodInhibition::Continue) {
            RestartPeriod(effect);
            executes = executes || policy == EffectPeriodInhibition::ExecuteAndRestart;
        }

        effect.released = true;
        if (!effect.awaitsCues) {
            owner_.Cues().Start(effect.Spec(), true);
        }
    }

    Settle();
    SyncAbilities(effect);
    TellInhibition(effect);
    if (executes && !effect.removed && !effect.IsInhibited()) {
        ExecutePeriodic(effect);
    }

    return Result<void>::Success();
}

void ActiveEffectList::TellInhibition(ActiveEffect& effect) noexcept {
    // 듣는 쪽이 억제를 다시 바꾸면 안쪽의 호출이 새 값을 모두에게 알린다. 그래서 여기서는 아직
    // 모르는 쪽에만 지금의 값을 알린다.
    RulesOf(effect).ForEachEntry([&](const EffectRuntimeRule& rule, EffectRuleContext& context,
                                     AttachedRules::Entry& entry) noexcept {
        const bool inhibited = effect.IsInhibited();
        if (!effect.removed && entry.attached && entry.toldInhibited != inhibited) {
            entry.toldInhibited = inhibited;
            rule.OnInhibitionChanged(context, inhibited);
        }

        return !effect.removed;
    });
    if (effect.announced && effect.reportedInhibited != effect.IsInhibited()) {
        effect.reportedInhibited = effect.IsInhibited();
        Raise(AbilityEffectEventKind::InhibitionChanged, effect);
    }
}

// --- 능력 ---

void ActiveEffectList::SyncAbilities(ActiveEffect& effect) noexcept {
    // 저장한 상태에서 돌아온 효과를 붙이는 동안에는 미룬다. 그 끝에 목록의 효과를 모두 맞춘다.
    if (!effect.abilities || owner_.IsAttachingRestored()) {
        return;
    }

    if (effect.removed || effect.IsInhibited()) {
        owner_.Abilities().TakeFrom(*effect.abilities);
    } else {
        owner_.Abilities().GiveFrom(effect.Spec(), effect.serial, *effect.abilities);
    }
}

void ActiveEffectList::CancelAbilities(const EffectSpecState& spec,
                                       EffectCancelWhen when) noexcept {
    const AbilityEffectTemplate& data = spec.Effect();
    const auto filterOf = [](const tags::TagIdSet& tags) noexcept {
        return tags.IsEmpty() ? nullptr : &tags;
    };
    const tags::TagIdSet* const with = filterOf(data.cancelWith);
    const tags::TagIdSet* const without = filterOf(data.cancelWithout);
    if (data.cancelWhen != when || (with == nullptr && without == nullptr)) {
        return;
    }

    const auto cancelled = owner_.Abilities().CancelMatching(with, without, NoAbility);
    // 능력을 받을 수 없는 컴포넌트에는 취소할 것도 없다.
    if (!cancelled && cancelled.Error() != ErrorCode::NotReady &&
        cancelled.Error() != ErrorCode::Unsupported) {
        Log::Error(LogAbilities, "Ability Effect ({Asset}) could not cancel abilities: {Error}",
                   data.name, ErrorCodeName(cancelled.Error()));
    }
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
        // 보는 동안 게임 코드가 효과를 더 붙일 수 있다. 새 것은 다음 되풀이에서 본다. 여기서 보면
        // 지운 효과가 새 효과를 부르는 고리가 한 번의 되풀이 안에서 끝나지 않는다.
        const usize count = effects_.Size();
        for (usize index = 0; index < count && !closing_; ++index) {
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
        if (effect.flips != StaysInhibited) {
            Log::Error(LogAbilities,
                       "Ability Effect ({Asset}) stays inhibited: its tag conditions changed more "
                       "than {Limit} times in a row",
                       data.name, MaxFlips);
            effect.flips = StaysInhibited;
        }

        return;
    }

    ++effect.flips;
    if (auto changed = ChangeInhibition(effect, Inhibition::Conditions, inhibited); !changed) {
        ReportNotGivenBack(effect, changed.Error());
        // 준 것을 되돌리며 태그가 바뀌었으므로 바로 다시 보게 된다. 그때 또 풀지 않는다.
        effect.flips = StaysInhibited;
    }
}

} // namespace rocks::detail
