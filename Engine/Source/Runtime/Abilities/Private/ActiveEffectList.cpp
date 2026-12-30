#include "ActiveEffectList.h"

#include "AbilitySystemAccess.h"
#include "AbilitySystemState.h"
#include "AbilityTrace.h"
#include "AbilityWorldState.h"
#include "AttributeSolver.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Tags/TagDictionary.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

using Applied = Result<AbilityEffectApplied>;

Applied Refuse(AbilityEffectRefusal refusal) noexcept {
    AbilityEffectApplied applied;
    applied.refusal = refusal;
    return Applied::Success(applied);
}

// 셈의 실패다. 셈하지 못한 것은 거절이고, 나머지는 오류다.
Applied RefuseOrFail(ErrorCode error, AbilityEffectRefusal refusal) noexcept {
    return error == ErrorCode::InvalidArgument ? Refuse(refusal) : Applied::Failure(error);
}

uint32 CountMissing(const EffectSpecState& spec) noexcept {
    uint32 count = 0;
    for (const EffectSpecState::ModifierValue& value : spec.Modifiers()) {
        count += value.hasAttribute ? 0u : 1u;
    }

    return count;
}

// onApplied로 이어지는 효과에 넘길 것이다.
EffectSpecState::LinkedData LinkedDataOf(const EffectSpecState& spec) noexcept {
    return spec.Effect().copyCallerData ? EffectSpecState::LinkedData::Copied
                                        : EffectSpecState::LinkedData::Fresh;
}

} // namespace

// --- 수명 ---

ActiveEffectList::ActiveEffectList(AbilitySystemState& owner,
                                   const SharedPtr<AbilityWorldState>& world,
                                   Allocator& allocator) noexcept
    : owner_(owner), world_(world), allocator_(&allocator), effects_(allocator) {
}

ActiveEffectList::~ActiveEffectList() = default;

ActiveEffectList::Lock::Lock(ActiveEffectList& list) noexcept
    : list_(list), hold_(list.owner_.SharedFromThis()) {
    ++list_.locks_;
}

ActiveEffectList::Lock::~Lock() {
    --list_.locks_;
    list_.Sweep();
    if (list_.locks_ == 0) {
        // 계산이 태그를 바꿨으면 그 알림이 여기서 간다.
        AttributeSolver::FlushWaiting();
    }
}

ActiveEffectList::Nesting::Nesting(ActiveEffectList& list) noexcept : lock_(list), list_(list) {
    if (list_.world_) {
        ++list_.world_->depth;
    }
}

ActiveEffectList::Nesting::~Nesting() {
    if (list_.world_) {
        --list_.world_->depth;
    }
}

bool ActiveEffectList::Nesting::IsTooDeep() const noexcept {
    return list_.world_ && list_.world_->depth > AbilityWorldState::MaxDepth;
}

ActiveEffectList::Change::Change(ActiveEffectList& list, uint64 serial) noexcept
    : nesting_(list), list_(list), serial_(serial) {
}

Result<ActiveEffect*> ActiveEffectList::Change::Effect() const noexcept {
    using Found = Result<ActiveEffect*>;
    if (AttributeSolver::IsSolving()) {
        return Found::Failure(ErrorCode::Busy);
    }

    ActiveEffect* const effect = list_.FindMutable(serial_);
    if (effect == nullptr) {
        return Found::Failure(ErrorCode::NotFound);
    }

    if (nesting_.IsTooDeep()) {
        Log::Error(LogAbilities,
                   "Ability Effect ({Asset}) is not changed: watchers change effects from each "
                   "other more than {Limit} levels deep",
                   effect->Spec().Effect().name, AbilityWorldState::MaxDepth);
        return Found::Failure(ErrorCode::CapacityExceeded);
    }

    return Found::Success(effect);
}

void ActiveEffectList::Sweep() noexcept {
    if (locks_ != 0) {
        return;
    }

    usize kept = 0;
    for (usize index = 0; index < effects_.Size(); ++index) {
        if (!effects_[index]->removed) {
            if (kept != index) {
                effects_[kept] = Move(effects_[index]);
            }

            ++kept;
        }
    }

    while (effects_.Size() > kept) {
        (void)effects_.TryPopBack();
    }
}

void ActiveEffectList::Close() noexcept {
    closing_ = true;
    const Lock lock(*this);
    // 여기서 부르는 함수는 효과를 더 붙이지 못한다.
    for (usize index = 0; index < effects_.Size(); ++index) {
        ActiveEffect& effect = *effects_[index];
        if (!effect.removed) {
            effect.removed = true;
            effect.removal = AbilityEffectRemoval::ComponentLeft;
            ReleaseSlots(effect);
            effect.attachment->Release();
            RulesOf(effect).ForEach(
                [](const EffectRuntimeRule& rule, EffectRuleContext& context) noexcept {
                    rule.OnRemoved(context, AbilityEffectRemoval::ComponentLeft);
                    return true;
                });
        }

        // 지우던 것도 여기서 알린다. 이 뒤에는 듣는 쪽이 없다.
        TellRemoval(effect);
    }
}

void ActiveEffectList::TellRemoval(ActiveEffect& effect) noexcept {
    if (effect.removalTold) {
        return;
    }

    effect.removalTold = true;
    AbilityEffectEvent event = MakeEvent(AbilityEffectEventKind::Removed, effect.Spec(), &effect);
    event.removal = effect.removal;
    owner_.NotifyEffect(event);
}

double ActiveEffectList::Now() const noexcept {
    return world_ && world_->itemTime.HasValue()
               ? world_->itemTime.Value()
               : owner_.Component().GetWorld().Clock().GameTimeSeconds();
}

// --- 조회 ---

const ActiveEffect* ActiveEffectList::Find(uint64 serial) const noexcept {
    for (const UniquePtr<ActiveEffect>& effect : effects_) {
        if (effect->serial == serial) {
            return effect->removed ? nullptr : effect.Get();
        }
    }

    return nullptr;
}

ActiveEffect* ActiveEffectList::FindMutable(uint64 serial) noexcept {
    return const_cast<ActiveEffect*>(Find(serial));
}

bool ActiveEffectList::StacksOn(const EffectSpecState& spec, const ActiveEffect& effect) noexcept {
    const AbilityEffectTemplate& data = spec.Effect();
    if (effect.removed || !(effect.Spec().Effect().asset == data.asset)) {
        return false;
    }

    switch (data.stacking) {
    case EffectStacking::None:
        return false;
    case EffectStacking::ByTarget:
        return true;
    case EffectStacking::BySource:
        return !spec.context.sourceComponent.IsNull() &&
               effect.Spec().context.sourceComponent == spec.context.sourceComponent;
    }

    return false;
}

ActiveEffect* ActiveEffectList::FindStack(const EffectSpecState& spec) noexcept {
    for (const UniquePtr<ActiveEffect>& effect : effects_) {
        if (StacksOn(spec, *effect)) {
            return effect.Get();
        }
    }

    return nullptr;
}

uint64 ActiveEffectList::ExtraStacks(tags::TagId tag) const noexcept {
    uint64 extra = 0;
    for (const UniquePtr<ActiveEffect>& effect : effects_) {
        const EffectSpecState& spec = effect->Spec();
        if (effect->removed || effect->IsInhibited() || spec.stackCount <= 1) {
            continue;
        }

        const tags::TagDictionary& dictionary = spec.grantedTags.Dictionary();
        for (const tags::TagIdSet* const granted :
             {&spec.Effect().grantedTags, &spec.grantedTags}) {
            for (const tags::TagId given : granted->Tags()) {
                extra += dictionary.Matches(given, tag) ? spec.stackCount - 1 : 0;
            }
        }
    }

    return extra;
}

AbilityEffectHandle ActiveEffectList::HandleOf(const ActiveEffect& effect) const noexcept {
    return AbilityEffectHandle{owner_.Component().Handle(), effect.serial};
}

uint32 ActiveEffectList::RemapHandles(ActorRegenerationRemap remap, void* user) noexcept {
    uint32 changed = 0;
    for (const UniquePtr<ActiveEffect>& effect : effects_) {
        AbilityEffectContext& context = effect->Spec().context;
        ObjectHandle ability = context.ability.Component();
        changed += RemapRegenerationHandle(context.instigator, remap, user) +
                   RemapRegenerationHandle(context.causer, remap, user) +
                   RemapRegenerationHandle(context.sourceComponent, remap, user) +
                   RemapRegenerationHandle(context.sourceObject, remap, user) +
                   RemapRegenerationHandle(ability, remap, user);
        context.ability.component = WeakObjectRef<Object>(ability);
    }

    return changed;
}

// --- 적용 ---

Applied ActiveEffectList::Apply(const EffectSpecState& original) noexcept {
    if (closing_ || !world_) {
        return Applied::Failure(ErrorCode::NotReady);
    }

    if (AttributeSolver::IsSolving() || owner_.IsReplacing()) {
        return Applied::Failure(ErrorCode::Busy);
    }

    const auto spec = original.TryClone(*allocator_);
    return spec ? ApplyOwned(spec.Value()) : Applied::Failure(spec.Error());
}

Applied ActiveEffectList::ApplyOwned(const SharedPtr<EffectSpecState>& spec) noexcept {
    // 넘침 효과가 부른 게임 코드가 컴포넌트를 World에서 뺐을 수 있다.
    if (closing_) {
        return Applied::Failure(ErrorCode::NotReady);
    }

    const Lock lock(*this);
    if (world_->depth >= AbilityWorldState::MaxDepth) {
        Log::Error(LogAbilities,
                   "Ability Effect ({Asset}) is refused: effects apply each other more than "
                   "{Limit} levels deep",
                   spec->Effect().name, AbilityWorldState::MaxDepth);
        TraceRefusedEffect(owner_, *spec, spec->stackCount, AbilityEffectRefusal::TooDeep);
        return Refuse(AbilityEffectRefusal::TooDeep);
    }

    // 붙이는 동안 spec의 수는 이미 쌓인 것과 더한 수가 된다.
    const uint32 stacks = spec->stackCount;
    ++world_->depth;
    auto applied = ApplyChecked(spec);
    --world_->depth;
    if (applied && applied.Value().refusal != AbilityEffectRefusal::None) {
        TraceRefusedEffect(owner_, *spec, stacks, applied.Value().refusal);
    }

    return applied;
}

Result<AbilityEffectRefusal>
ActiveEffectList::CheckApplication(const SharedPtr<EffectSpecState>& spec, bool tells) noexcept {
    using Checked = Result<AbilityEffectRefusal>;
    if (auto captured = spec->CaptureTargetTags(owner_); !captured) {
        return Checked::Failure(captured.Error());
    }

    const auto immune = FindImmunity(*spec);
    if (!immune) {
        return Checked::Failure(immune.Error());
    }

    if (immune.Value() != nullptr) {
        if (tells) {
            AbilityEffectEvent event = MakeEvent(AbilityEffectEventKind::Blocked, *spec, nullptr);
            event.effect = HandleOf(*immune.Value());
            owner_.NotifyEffect(event);
        }

        return closing_ ? Checked::Failure(ErrorCode::NotReady)
                        : Checked::Success(AbilityEffectRefusal::Immune);
    }

    const bool allowed = AllowsApplication(spec);
    // 규칙이 부른 게임 코드가 컴포넌트를 World에서 뺐을 수 있다.
    if (closing_) {
        return Checked::Failure(ErrorCode::NotReady);
    }

    return Checked::Success(allowed ? AbilityEffectRefusal::None : AbilityEffectRefusal::Rule);
}

Applied ActiveEffectList::ApplyChecked(const SharedPtr<EffectSpecState>& spec) noexcept {
    const auto refusal = CheckApplication(spec, true);
    if (!refusal) {
        return Applied::Failure(refusal.Error());
    }

    if (refusal.Value() != AbilityEffectRefusal::None) {
        return Refuse(refusal.Value());
    }

    return spec->Effect().IsInstant() ? ApplyInstant(spec) : Attach(spec);
}

Result<AbilityEffectRefusal>
ActiveEffectList::Rehearse(const SharedPtr<EffectSpecState>& spec) noexcept {
    using Checked = Result<AbilityEffectRefusal>;
    if (closing_ || !world_) {
        return Checked::Failure(ErrorCode::NotReady);
    }

    if (AttributeSolver::IsSolving()) {
        return Checked::Failure(ErrorCode::Busy);
    }

    const Lock lock(*this);
    auto refusal = CheckApplication(spec, false);
    if (!refusal || refusal.Value() != AbilityEffectRefusal::None) {
        return refusal;
    }

    const auto refuseOrFail = [](ErrorCode error, AbilityEffectRefusal cause) noexcept {
        return error == ErrorCode::InvalidArgument ? Checked::Success(cause)
                                                   : Checked::Failure(error);
    };
    if (auto captured = spec->CaptureTarget(owner_); !captured) {
        return Checked::Failure(captured.Error());
    }

    if (auto calculated = spec->CalculateModifiers(owner_); !calculated) {
        return refuseOrFail(calculated.Error(), AbilityEffectRefusal::InvalidMagnitude);
    }

    const AbilityEffectTemplate& data = spec->Effect();
    if (data.IsInstant()) {
        return refusal;
    }

    const ActiveEffect* const found = FindStack(*spec);
    const uint64 stacks = found != nullptr ? found->Spec().stackCount : 0u;
    const bool overflows = data.stacking != EffectStacking::None && data.stackLimit != 0 &&
                           stacks + spec->stackCount > data.stackLimit;
    if (overflows && data.denyOverflow && (data.clearOnOverflow || stacks >= data.stackLimit)) {
        return Checked::Success(AbilityEffectRefusal::StackOverflow);
    }

    if (const auto timing = CalculateTiming(*spec, found); !timing) {
        return refuseOrFail(timing.Error(), AbilityEffectRefusal::InvalidDuration);
    }

    return refusal;
}

Applied ActiveEffectList::ApplyInstant(const SharedPtr<EffectSpecState>& spec) noexcept {
    if (auto captured = spec->CaptureTarget(owner_); !captured) {
        return Applied::Failure(captured.Error());
    }

    if (auto calculated = spec->CalculateModifiers(owner_); !calculated) {
        return RefuseOrFail(calculated.Error(), AbilityEffectRefusal::InvalidMagnitude);
    }

    AbilityEffectApplied applied;
    applied.outcome = AbilityEffectOutcome::Executed;
    applied.skippedModifiers = CountMissing(*spec);
    const EffectRuleCalls rules{owner_, spec, {}, {}};
    const auto executed = Execute(rules);
    if (!executed) {
        return Applied::Failure(executed.Error());
    }

    applied.failedModifiers = executed.Value();

    RemoveOthers(*spec);
    CancelAbilities(*spec, EffectCancelWhen::Applied);
    rules.ForEach([this](const EffectRuntimeRule& rule, EffectRuleContext& context) noexcept {
        if (!closing_) {
            rule.OnApplied(context);
        }

        return !closing_;
    });
    ApplyLinks(*spec, spec->Effect().onApplied, LinkedDataOf(*spec), nullptr);
    RaiseApplied(spec, nullptr);
    return Applied::Success(applied);
}

void ActiveEffectList::ApplyOverflow(const EffectSpecState& spec) noexcept {
    for (const uint32 index : spec.Effect().overflowEffects) {
        (void)ApplyLinked(spec, index, EffectSpecState::LinkedData::Copied);
    }
}

Applied ActiveEffectList::Attach(const SharedPtr<EffectSpecState>& spec) noexcept {
    const AbilityEffectTemplate& data = spec->Effect();
    const bool needsDictionary = !data.grantedTags.IsEmpty() || !spec->grantedTags.IsEmpty() ||
                                 !data.grantedAbilities.IsEmpty() ||
                                 !data.blockedAbilities.IsEmpty();
    if (owner_.Tags() == nullptr && needsDictionary) {
        return Applied::Failure(ErrorCode::Unsupported);
    }

    ActiveEffect* found = FindStack(*spec);
    const auto total = [&]() noexcept {
        return uint64{found != nullptr ? found->Spec().stackCount : 0u} + spec->stackCount;
    };
    const bool limited = data.stacking != EffectStacking::None && data.stackLimit != 0;
    if (limited && total() > data.stackLimit) {
        ApplyOverflow(*spec);
        if (closing_) {
            return Applied::Failure(ErrorCode::NotReady);
        }

        // 넘침 효과가 이 효과를 지우거나 쌓았을 수 있다.
        found = FindStack(*spec);
        if (data.denyOverflow && data.clearOnOverflow) {
            if (found != nullptr) {
                RemoveAll(*found, AbilityEffectRemoval::Overflow);
            }

            return Refuse(AbilityEffectRefusal::StackOverflow);
        }

        if (data.denyOverflow && found != nullptr && found->Spec().stackCount >= data.stackLimit) {
            return Refuse(AbilityEffectRefusal::StackOverflow);
        }
    }

    const uint64 limit = limited ? data.stackLimit : NumericLimits<uint32>::Max();
    spec->stackCount = static_cast<uint32>(math::Min(total(), limit));
    return AttachStacks(spec, found);
}

Result<ActiveEffectList::Timing>
ActiveEffectList::CalculateTiming(const EffectSpecState& spec,
                                  const ActiveEffect* found) const noexcept {
    using Calculated = Result<Timing>;
    Timing timing;
    const bool hadDuration = found != nullptr && found->HasDuration();
    if (spec.Effect().durationPolicy == EffectDurationPolicy::Timed) {
        const auto full = spec.CalculateDuration(owner_);
        if (!full) {
            return Calculated::Failure(full.Error());
        }

        timing.fullDuration = full.Value();
        timing.duration = full.Value();
        const EffectStackDuration policy = spec.Effect().stackDuration;
        timing.restarts = !hadDuration || policy != EffectStackDuration::Keep;
        if (hadDuration && policy == EffectStackDuration::Extend) {
            const double remaining = math::Max(found->EndTime() - Now(), 0.0);
            const auto extended = spec.CalculateDuration(owner_, static_cast<float>(remaining));
            if (!extended) {
                return Calculated::Failure(extended.Error());
            }

            timing.duration = extended.Value();
        }
    } else {
        timing.restarts = found == nullptr || hadDuration;
    }

    const auto period = spec.CalculatePeriod();
    if (!period) {
        return Calculated::Failure(period.Error());
    }

    timing.period = period.Value();
    return Calculated::Success(timing);
}

Applied ActiveEffectList::AttachStacks(const SharedPtr<EffectSpecState>& spec,
                                       ActiveEffect* found) noexcept {
    if (auto captured = spec->CaptureTarget(owner_); !captured) {
        return Applied::Failure(captured.Error());
    }

    // 넘침 효과나 규칙이 부른 게임 코드가 대상의 태그를 바꿨을 수 있다.
    const AbilityEffectTemplate& data = spec->Effect();
    if (!data.removalTags.IsEmpty() && data.removalTags.Matches(spec->TargetTags())) {
        return Refuse(AbilityEffectRefusal::Rule);
    }

    if (auto calculated = spec->CalculateModifiers(owner_); !calculated) {
        return RefuseOrFail(calculated.Error(), AbilityEffectRefusal::InvalidMagnitude);
    }

    const auto timing = CalculateTiming(*spec, found);
    if (!timing) {
        return RefuseOrFail(timing.Error(), AbilityEffectRefusal::InvalidDuration);
    }

    auto attachment = UniquePtr<EffectAttachment>::TryMake(
        *allocator_, owner_, spec, found != nullptr ? found->serial : nextSerial_, *allocator_);
    if (!attachment) {
        return Applied::Failure(attachment.Error());
    }

    const bool isNew = found == nullptr;
    UniquePtr<ActiveEffect> created;
    if (isNew) {
        auto rules = AttachedRules::TryMake(spec->Effects(), spec->Index(), *allocator_);
        if (!rules) {
            return Applied::Failure(rules.Error());
        }

        auto abilities = AttachedAbilities::TryMake(spec->Effects(), spec->Index(), *allocator_);
        if (!abilities) {
            return Applied::Failure(abilities.Error());
        }

        auto made = UniquePtr<ActiveEffect>::TryMake(*allocator_, *allocator_);
        if (!made) {
            return Applied::Failure(made.Error());
        }

        if (auto reserved = effects_.TryReserve(effects_.Size() + 1); !reserved) {
            return Applied::Failure(reserved.Error());
        }

        created = Move(made.Value());
        created->serial = nextSerial_;
        created->rules = Move(rules.Value());
        created->abilities = Move(abilities.Value());
        created->inhibitedBy = created->InhibitedByWith(
            Inhibition::Conditions, !data.ongoingTags.Matches(spec->TargetTags()));
        created->inhibitedBy =
            created->InhibitedByWith(Inhibition::Attaching, static_cast<bool>(created->rules));
    }

    ActiveEffect& effect = isNew ? *created : *found;
    const auto slots = MakeSlots(effect, *spec);
    if (!slots) {
        return Applied::Failure(slots.Error());
    }

    if (!effect.IsInhibited()) {
        // 새 것을 준 뒤에 앞의 것을 뺀다. 둘 다 준 태그는 사라졌다 생기지 않고, 실패하면 앞의 것이
        // 그대로다.
        if (auto given = attachment.Value()->Give(isNew ? nullptr : effect.attachment.Get());
            !given) {
            DropNewSlots(effect, slots.Value());
            return Applied::Failure(given.Error());
        }

        if (!isNew) {
            effect.attachment->Take();
        }
    }

    const uint32 stacksBefore = isNew ? 0u : effect.Spec().stackCount;
    // 여기부터는 실패하지 않는다.
    ++stackRevision_;
    const SharedPtr<EffectSpecState> before =
        isNew ? SharedPtr<EffectSpecState>{} : effect.attachment->Spec();
    effect.attachment = Move(attachment.Value());
    effect.released = effect.released || !effect.IsInhibited();
    // 에셋을 고쳐 다시 읽으면 쌓을 때 사본이 바뀐다.
    reviewsAgain_ = reviewsAgain_ || !data.ongoingTags.IsEmpty() || !data.removalTags.IsEmpty() ||
                    (before && &before->Effect() != &data);
    StartTimers(effect, slots.Value(), timing.Value(), isNew);
    if (isNew) {
        effect.reportedStacks = spec->stackCount;
        ++nextSerial_;
        (void)effects_.TryPushBack(Move(created));
    }

    AbilityEffectApplied applied;
    applied.outcome = AbilityEffectOutcome::Attached;
    applied.skippedModifiers = CountMissing(*spec);
    applied.addedStacks = spec->stackCount > stacksBefore ? spec->stackCount - stacksBefore : 0u;
    applied.effect = HandleOf(effect);
    if (!effect.IsInhibited()) {
        // 신호는 게임 코드를 부르기 전에 보낸다. 그래서 켜고 끄는 차례가 뒤집히지 않는다.
        if (before) {
            owner_.Cues().Finish(*before);
        }

        if (!effect.awaitsCues) {
            owner_.Cues().Start(*spec, isNew || !data.suppressStackCues);
        }
    }

    // 아래에서 부르는 게임 코드가 이 효과를 지우거나 또 쌓을 수 있다. Lock이 있어 자리는 남는다.
    Settle();
    if (isNew) {
        // 게임 규칙이 있으면 규칙을 시작한 뒤에 준다.
        SyncAbilities(effect);
        if (auto started = StartRules(effect); !started) {
            return Applied::Failure(started.Error());
        }
    }

    if (!effect.removed) {
        RemoveOthers(*spec);
    }

    if (!effect.removed) {
        CancelAbilities(*spec, EffectCancelWhen::Applied);
    }

    const EffectRuleCalls rules{owner_, spec, effect.rules, applied.effect};
    rules.ForEach([&](const EffectRuntimeRule& rule, EffectRuleContext& context) noexcept {
        if (!effect.removed) {
            rule.OnApplied(context);
        }

        return !effect.removed;
    });
    ApplyLinks(*spec, data.onApplied, LinkedDataOf(*spec), &effect);
    if (!effect.removed) {
        // 붙는 가운데 쌓여 미룬 실행도 여기서 한 번에 한다.
        const bool starts =
            data.executeOnApply && (isNew || data.stackPeriod == EffectStackPeriod::Restart);
        const bool executes = data.HasPeriod() && (starts || effect.executesWhenReleased);
        effect.executesWhenReleased = executes && effect.IsInhibited();
        if (executes && !effect.IsInhibited()) {
            ExecutePeriodic(effect);
        }
    }

    RaiseStacks(effect);
    if (!isNew && timing.Value().restarts) {
        Raise(AbilityEffectEventKind::TimeChanged, effect);
    }

    if (!effect.removed) {
        RaiseApplied(spec, &effect);
    }

    return Applied::Success(applied);
}

// --- 일정 ---

Result<ActiveEffectList::Slots> ActiveEffectList::MakeSlots(const ActiveEffect& effect,
                                                            const EffectSpecState& spec) noexcept {
    using Made = Result<Slots>;
    Slots slots;
    if (spec.Effect().durationPolicy == EffectDurationPolicy::Timed) {
        slots.expiry = effect.expirySlot;
        if (!effect.HasDuration()) {
            const auto made = world_->schedule.Create(EffectScheduleKind::Expiry,
                                                      owner_.SharedFromThis(), effect.serial);
            if (!made) {
                return Made::Failure(made.Error());
            }

            slots.expiry = made.Value();
        }
    }

    if (spec.Effect().HasPeriod()) {
        slots.period = effect.periodSlot;
        if (!effect.HasPeriod()) {
            const auto made = world_->schedule.Create(EffectScheduleKind::Period,
                                                      owner_.SharedFromThis(), effect.serial);
            if (!made) {
                DropNewSlots(effect, slots);
                return Made::Failure(made.Error());
            }

            slots.period = made.Value();
        }
    }

    return Made::Success(slots);
}

void ActiveEffectList::DropNewSlots(const ActiveEffect& effect, const Slots& slots) noexcept {
    if (slots.expiry != effect.expirySlot) {
        world_->schedule.Destroy(slots.expiry);
    }

    if (slots.period != effect.periodSlot) {
        world_->schedule.Destroy(slots.period);
    }
}

void ActiveEffectList::ReleaseSlots(ActiveEffect& effect) noexcept {
    world_->schedule.Destroy(effect.expirySlot);
    world_->schedule.Destroy(effect.periodSlot);
    effect.expirySlot = EffectSchedule::NoSlot;
    effect.periodSlot = EffectSchedule::NoSlot;
}

void ActiveEffectList::StartTimers(ActiveEffect& effect, const Slots& slots, const Timing& timing,
                                   bool isNew) noexcept {
    // 에셋을 고쳐 다시 읽으면 기간이나 주기가 생기거나 없어질 수 있다.
    const bool hadPeriod = effect.HasPeriod();
    const uint32 oldExpiry = effect.expirySlot;
    const uint32 oldPeriod = effect.periodSlot;
    effect.expirySlot = slots.expiry;
    effect.periodSlot = slots.period;
    if (slots.expiry != oldExpiry) {
        world_->schedule.Destroy(oldExpiry);
    }

    if (slots.period != oldPeriod) {
        world_->schedule.Destroy(oldPeriod);
    }

    effect.fullDuration = timing.fullDuration;
    if (timing.restarts) {
        effect.start = Now();
        effect.duration = timing.duration;
        if (effect.HasDuration()) {
            world_->schedule.Start(effect.expirySlot, effect.EndTime());
        }
    }

    if (!effect.HasPeriod()) {
        return;
    }

    if (isNew || !hadPeriod || effect.Spec().Effect().stackPeriod == EffectStackPeriod::Restart) {
        effect.period = timing.period;
        RestartPeriod(effect);
    } else if (effect.period != timing.period) {
        // 다음 실행은 앞의 박자 그대로고, 그 뒤부터 새 주기다.
        effect.periodStart = effect.NextPeriodTime();
        effect.periodCount = 0;
        effect.period = timing.period;
    }
}

void ActiveEffectList::RestartDuration(ActiveEffect& effect) noexcept {
    effect.start = Now();
    effect.duration = effect.fullDuration;
    world_->schedule.Start(effect.expirySlot, effect.EndTime());
}

void ActiveEffectList::RestartPeriod(ActiveEffect& effect) noexcept {
    effect.periodStart = Now();
    effect.periodCount = 1;
    world_->schedule.Start(effect.periodSlot, effect.NextPeriodTime());
}

void ActiveEffectList::RunDue(uint64 serial, EffectScheduleKind kind) noexcept {
    const Lock lock(*this);
    ActiveEffect* const effect = FindMutable(serial);
    if (effect == nullptr) {
        return;
    }

    if (kind == EffectScheduleKind::Period) {
        RunPeriod(*effect);
    } else {
        Expire(*effect);
    }
}

void ActiveEffectList::RunPeriod(ActiveEffect& effect) noexcept {
    // 실행하는 동안 부른 게임 코드가 주기를 다시 셀 수 있으므로 다음을 먼저 정한다.
    ++effect.periodCount;
    world_->schedule.Start(effect.periodSlot, effect.NextPeriodTime());
    if (!effect.IsInhibited()) {
        ExecutePeriodic(effect);
    }
}

void ActiveEffectList::Expire(ActiveEffect& effect) noexcept {
    const AbilityEffectTemplate& data = effect.Spec().Effect();
    const uint32 stacks = effect.Spec().stackCount;
    const bool removesOne = data.stackExpiration == EffectStackExpiration::RemoveOneAndRefresh;
    const bool stays =
        data.stacking != EffectStacking::None &&
        (data.stackExpiration == EffectStackExpiration::Refresh || (removesOne && stacks > 1));
    if (stays) {
        RestartDuration(effect);
        if (removesOne) {
            ChangeStacks(effect, stacks - 1);
        }

        Raise(AbilityEffectEventKind::TimeChanged, effect);
        Raise(AbilityEffectEventKind::DurationEnded, effect);
        return;
    }

    const double end = effect.EndTime();
    if (effect.HasPeriod() && !effect.IsInhibited() &&
        effect.NextPeriodTime() <= end + ActiveEffect::SameTimeSeconds) {
        RunPeriod(effect);
    }

    // 마지막 실행이 부른 게임 코드가 이 효과를 지우거나 기간을 늘렸을 수 있다.
    if (!effect.removed && effect.HasDuration() && effect.EndTime() <= end) {
        RemoveAll(effect, AbilityEffectRemoval::Expired);
    }
}

// --- 고치기 ---

Result<void> ActiveEffectList::ApplyChange(ActiveEffect& effect) noexcept {
    if (auto calculated = effect.attachment->Recalculate(); !calculated) {
        return calculated;
    }

    if (!effect.IsInhibited()) {
        effect.attachment->Push();
        (void)effect.attachment->GiveKnown();
    }

    Settle();
    return Result<void>::Success();
}

void ActiveEffectList::OnDependencyChanged(uint64 serial) noexcept {
    const Change change(*this, serial);
    const auto found = change.Effect();
    if (!found) {
        if (found.Error() == ErrorCode::Busy) {
            Log::Error(LogAbilities,
                       "Ability Effects can't be recalculated while attributes are calculated; "
                       "EffectDependency::Notify was called too early");
        }

        return;
    }

    // 셈하지 못한 까닭은 로그에 있다.
    (void)ApplyChange(*found.Value());
}

void ActiveEffectList::ChangeStacks(ActiveEffect& effect, uint32 stacks) noexcept {
    effect.Spec().stackCount = stacks;
    ++stackRevision_;
    // 셈하지 못한 까닭은 로그에 있다. 그래도 쌓인 수는 바뀌었으므로 세는 쪽이 듣는다.
    if (!ApplyChange(effect)) {
        Settle();
    }

    RaiseStacks(effect);
}

void ActiveEffectList::RemoveAll(ActiveEffect& effect, AbilityEffectRemoval reason) noexcept {
    Detach(effect, reason);
    ApplyCompletion(effect, reason);
    FinishRemoval(effect);
}

void ActiveEffectList::Undo(ActiveEffect& effect) noexcept {
    Detach(effect, AbilityEffectRemoval::Removed);
    FinishRemoval(effect);
}

void ActiveEffectList::Detach(ActiveEffect& effect, AbilityEffectRemoval reason) noexcept {
    // 알림을 받는 쪽이 조회해도 이 효과가 나오지 않게 먼저 표시한다.
    effect.removed = true;
    effect.removal = reason;
    ReleaseSlots(effect);
    if (!effect.IsInhibited()) {
        effect.attachment->Take();
        owner_.Cues().Finish(effect.Spec());
    }

    Settle();
    SyncAbilities(effect);
    RulesOf(effect).ForEach(
        [reason](const EffectRuntimeRule& rule, EffectRuleContext& context) noexcept {
            rule.OnRemoved(context, reason);
            return true;
        });
}

void ActiveEffectList::FinishRemoval(ActiveEffect& effect) noexcept {
    RemoveLinked(effect);
    TellRemoval(effect);
    owner_.ReleaseEffectWatches(effect.serial);
}

Result<void> ActiveEffectList::Remove(uint64 serial, uint32 stacks) noexcept {
    if (stacks == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Change change(*this, serial);
    const auto found = change.Effect();
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    RemoveStacks(*found.Value(), stacks);
    return Result<void>::Success();
}

void ActiveEffectList::RemoveStacks(ActiveEffect& effect, uint32 stacks) noexcept {
    const uint32 count = effect.Spec().stackCount;
    if (stacks < count) {
        ChangeStacks(effect, count - stacks);
    } else {
        RemoveAll(effect, AbilityEffectRemoval::Removed);
    }
}

Result<void> ActiveEffectList::SetDuration(uint64 serial, double seconds) noexcept {
    const Change change(*this, serial);
    const auto found = change.Effect();
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    ActiveEffect& effect = *found.Value();
    if (!effect.HasDuration()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 이미 지난 시각으로 끝낼 수는 없다. 그러면 지금 끝난다. 일정의 일을 하는 동안에는 지금보다
    // 뒤로 둔다. 끝날 때마다 기간을 줄이는 코드가 있어도 시간이 앞으로 간다.
    const double elapsed = Now() - effect.start;
    const double earliest = world_->itemTime.HasValue() ? elapsed + AbilityMinimumSeconds : elapsed;
    const double duration = math::Max(seconds, math::Min(earliest, effect.duration));
    if (duration == effect.duration) {
        return Result<void>::Success();
    }

    effect.duration = duration;
    world_->schedule.Start(effect.expirySlot, effect.EndTime());
    Raise(AbilityEffectEventKind::TimeChanged, effect);
    return Result<void>::Success();
}

Result<void> ActiveEffectList::SetLevel(uint64 serial, float level) noexcept {
    const Change change(*this, serial);
    const auto found = change.Effect();
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    ActiveEffect& effect = *found.Value();
    const float old = effect.Spec().level;
    effect.Spec().level = level;
    auto changed = ApplyChange(effect);
    if (!changed) {
        effect.Spec().level = old;
        (void)effect.attachment->Recalculate();
    }

    return changed;
}

Result<void> ActiveEffectList::SetCallerValue(uint64 serial, tags::TagId tag, Name name,
                                              float value) noexcept {
    const Change change(*this, serial);
    const auto found = change.Effect();
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    ActiveEffect& effect = *found.Value();
    EffectSpecState& spec = effect.Spec();
    const float* const known = spec.FindCallerValue(tag, name);
    const Optional<float> old = known != nullptr ? Optional<float>(*known) : Optional<float>{};
    if (auto set = spec.SetCallerValue(tag, name, value); !set) {
        return set;
    }

    auto changed = ApplyChange(effect);
    if (!changed) {
        if (old.HasValue()) {
            (void)spec.SetCallerValue(tag, name, old.Value());
        } else {
            spec.RemoveCallerValue(tag, name);
        }

        (void)effect.attachment->Recalculate();
    }

    return changed;
}

bool ActiveEffectList::OnAttributesAppeared() noexcept {
    bool added = false;
    for (const UniquePtr<ActiveEffect>& effect : effects_) {
        if (!effect->removed && !effect->IsInhibited()) {
            added = effect->attachment->AddMissing() || added;
        }
    }

    return added;
}

void ActiveEffectList::GiveLater() noexcept {
    givesLater_ = true;
    owner_.Flush();
}

bool ActiveEffectList::GiveWaiting() noexcept {
    if (!givesLater_) {
        return false;
    }

    givesLater_ = false;
    bool given = false;
    for (const UniquePtr<ActiveEffect>& effect : effects_) {
        if (!effect->removed && !effect->IsInhibited()) {
            given = effect->attachment->GiveKnown() || given;
        }
    }

    return given;
}

void ActiveEffectList::RefreshConditions(const tags::TagIdSet& owned) noexcept {
    for (const UniquePtr<ActiveEffect>& effect : effects_) {
        if (!effect->removed && !effect->IsInhibited()) {
            effect->attachment->RefreshConditions(owned);
        }
    }
}

// --- 알림 ---

void ActiveEffectList::Settle() noexcept {
    if (auto settled = owner_.Settle(); !settled) {
        Log::Error(LogAbilities, "Attributes could not be recalculated after an effect: {Error}",
                   ErrorCodeName(settled.Error()));
    }
}

AbilityEffectEvent ActiveEffectList::MakeEvent(AbilityEffectEventKind kind,
                                               const EffectSpecState& spec,
                                               const ActiveEffect* effect) const noexcept {
    const uint32 stacks = effect != nullptr ? effect->Spec().stackCount : spec.stackCount;
    return AbilityEffectEvent{.kind = kind,
                              .effect =
                                  effect != nullptr ? HandleOf(*effect) : AbilityEffectHandle{},
                              .target = owner_.Component().Handle(),
                              .data = spec.Effect(),
                              .context = spec.context,
                              .spec = spec,
                              .level = spec.level,
                              .oldStacks = stacks,
                              .stacks = stacks,
                              .inhibited = effect != nullptr && effect->IsInhibited()};
}

void ActiveEffectList::Raise(AbilityEffectEventKind kind, const ActiveEffect& effect) noexcept {
    if (!effect.removed) {
        // 알림을 받는 쪽이 이 효과에 쌓아도 알림의 참조가 살아 있어야 한다.
        const SharedPtr<EffectSpecState> spec = effect.attachment->Spec();
        owner_.NotifyEffect(MakeEvent(kind, *spec, &effect));
    }
}

void ActiveEffectList::RaiseStacks(ActiveEffect& effect) noexcept {
    const uint32 old = effect.reportedStacks;
    if (effect.removed || old == effect.Spec().stackCount) {
        return;
    }

    effect.reportedStacks = effect.Spec().stackCount;
    const SharedPtr<EffectSpecState> spec = effect.attachment->Spec();
    AbilityEffectEvent event = MakeEvent(AbilityEffectEventKind::StacksChanged, *spec, &effect);
    event.oldStacks = old;
    owner_.NotifyEffect(event);
}

void ActiveEffectList::RaiseApplied(const SharedPtr<EffectSpecState>& spec,
                                    ActiveEffect* effect) noexcept {
    if (effect != nullptr) {
        effect->announced = true;
        effect->reportedInhibited = effect->IsInhibited();
    }

    const SharedPtr<AbilitySystemState> source =
        AbilitySystemAccess::StateOf(owner_.Component().GetWorld(), spec->context.sourceComponent);
    AbilityEffectEvent event = MakeEvent(AbilityEffectEventKind::Applied, *spec, effect);
    owner_.NotifyEffect(event);
    if (source) {
        event.kind = AbilityEffectEventKind::AppliedToTarget;
        source->NotifyEffect(event);
    }
}

} // namespace rocks::detail
