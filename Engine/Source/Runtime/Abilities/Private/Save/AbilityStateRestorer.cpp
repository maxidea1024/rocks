#include "AbilityStateRestorer.h"

#include "../AbilityKitList.h"
#include "../AbilityWorldState.h"
#include "../EffectAttachment.h"
#include "AbilitySavedValues.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Tags/TagValues.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// 복구가 끝나면 어디서 돌아가든 보통 때로 돌린다.
class [[nodiscard]] RestoreScope {
public:
    explicit RestoreScope(AbilitySystemState& state) noexcept : state_(state) {
        state_.SetRestorePhase(AbilitySystemState::RestorePhase::Replacing);
    }

    ~RestoreScope() {
        state_.SetRestorePhase(AbilitySystemState::RestorePhase::None);
    }

    RestoreScope(const RestoreScope&) = delete;
    RestoreScope& operator=(const RestoreScope&) = delete;

private:
    AbilitySystemState& state_;
};

// 저장한 시간이 쓸 수 있는 값인지다. NaN도 여기서 걸린다.
bool IsUsableTime(double seconds, double least) noexcept {
    return math::IsFinite(seconds) && seconds >= least;
}

void ReportNotRestored(const ActiveEffect& effect, ErrorCode error) noexcept {
    Log::Error(LogAbilities, "Ability Effect ({Asset}) could not be restored: {Error}",
               effect.Spec().Effect().name, ErrorCodeName(error));
}

} // namespace

AbilityStateRestorer::AbilityStateRestorer(AbilitySystemState& state, const AbilitySaveState& saved,
                                           const AbilityStateLease& lease,
                                           Allocator& allocator) noexcept
    : state_(state), list_(state.Effects()), saved_(saved), lease_(lease), allocator_(&allocator),
      items_(allocator), kits_(allocator), nextKits_(allocator), keptKits_(allocator),
      attachedSets_(allocator), lostAbilities_(allocator) {
}

AbilityStateRestorer::~AbilityStateRestorer() {
    // 목록에 넣지 못한 것의 일정을 버린다.
    for (Item& item : items_) {
        if (item.prepared) {
            list_.ReleaseSlots(*item.prepared);
        }
    }
}

// --- 준비 ---

Result<void> AbilityStateRestorer::Check() const noexcept {
    if (state_.Attributes().IsInHook() || state_.IsFlushing() || state_.IsRestoring() ||
        list_.IsLocked() || state_.Abilities().IsLocked() || state_.Kits().IsChanging()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (state_.IsClosed() || !state_.WorldState() ||
        state_.Component().GetState() == ComponentState::Constructed || !lease_.IsFinished()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return state_.Abilities().HasAuthority() ? Result<void>::Success()
                                             : Result<void>::Failure(ErrorCode::Unsupported);
}

Result<AbilityRestoreReport> AbilityStateRestorer::Run() noexcept {
    using Restored = Result<AbilityRestoreReport>;
    if (auto checked = Check(); !checked) {
        return Restored::Failure(checked.Error());
    }

    // 여기서부터 부른 게임 코드가 컴포넌트를 World에서 뺄 수 있다.
    const SharedPtr<AbilitySystemState> hold = state_.SharedFromThis();
    const RestoreScope scope(state_);
    if (auto prepared = Prepare(); !prepared) {
        UndoKitSets();
        // 묶음을 붙이며 부른 hook이 바꾼 것을 알린다.
        state_.SetRestorePhase(AbilitySystemState::RestorePhase::None);
        state_.Flush();
        return Restored::Failure(prepared.Error());
    }

    // 지운 효과의 자리를 지킨다.
    const ActiveEffectList::Lock lock(list_);
    RemoveCurrent();
    if (state_.IsClosed()) {
        return Restored::Failure(ErrorCode::NotReady);
    }

    state_.Kits().Replace(Move(nextKits_));
    state_.Attributes().DiscardParked();
    RestoreTags();
    RestoreAttributes();
    AttachEffects();
    state_.SetRestorePhase(AbilitySystemState::RestorePhase::Attaching);
    // 셈하지 못한 효과가 남아 있는 동안에는 게임 코드를 부르지 않는다. 다시 세지 못한 까닭은
    // SettleAttributes가 알린다.
    (void)state_.EvaluateRestored();
    GiveRemaining();
    SettleAttributes();
    RefreshMagnitudes();
    using Step = void (AbilityStateRestorer::*)() noexcept;
    constexpr Step GameSteps[] = {
        &AbilityStateRestorer::AttachRules, &AbilityStateRestorer::RestoreCues,
        &AbilityStateRestorer::TellRestored, &AbilityStateRestorer::GiveAbilities,
        &AbilityStateRestorer::FinishKits};
    for (const Step step : GameSteps) {
        if (!state_.IsClosed()) {
            (this->*step)();
        }
    }

    if (state_.IsClosed()) {
        return Restored::Failure(ErrorCode::NotReady);
    }

    state_.MarkRestored();
    for (const Item& item : items_) {
        report_.reducedStacks += item.effect != nullptr && item.reduced ? 1u : 0u;
    }

    if (!report_.IsClean()) {
        const AbilitySystemComponent& component = state_.Component();
        Log::Warning(LogAbilities,
                     "The restored ability state of actor {Owner} differs from the saved one: "
                     "{Effects} effects, {Abilities} abilities, {Kits} ability kits, {Attributes} "
                     "attributes and {Tags} tags are left out, {Stacks} effects lost stacks, "
                     "{Clamped} attributes were clamped",
                     component.GetWorld().GetEntityId(component.GetOwner()), report_.skippedEffects,
                     report_.skippedAbilities, report_.skippedKits, report_.skippedAttributes,
                     report_.skippedTags, report_.reducedStacks, report_.clampedAttributes);
    }

    return Restored::Success(report_);
}

Result<void> AbilityStateRestorer::CheckLease() const noexcept {
    // 태그의 번호는 사전마다 다르다. 다른 World에서 읽은 lease면 쓰지 못한다.
    const TagCountMap* const counts = state_.Tags();
    for (const AbilityStateLease::Entry& entry : lease_.entries_) {
        const SharedPtr<const AbilityTemplateSet> templates = entry.lease.Templates();
        if (templates && counts != nullptr && &templates->Dictionary() != &counts->Dictionary()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const auto lacks = [&](AssetId asset, TypeId type) noexcept {
        return !asset.IsNull() && lease_.Find(asset, type) == nullptr;
    };
    for (const AbilitySavedEffect& effect : saved_.effects) {
        if (lacks(effect.effect.asset, TypeIdOf<AbilityEffect>())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const AbilitySavedAbility& ability : saved_.abilities) {
        if (lacks(ability.definition.asset, TypeIdOf<AbilityDefinition>())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const AbilitySavedKit& kit : saved_.kits) {
        if (lacks(kit.kit.asset, TypeIdOf<AbilityKit>())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<void> AbilityStateRestorer::Prepare() noexcept {
    if (auto checked = CheckLease(); !checked) {
        return checked;
    }

    now_ = list_.Now();
    if (auto sized = items_.TryResize(saved_.effects.Size()); !sized) {
        return sized;
    }

    if (auto prepared = PrepareKits(); !prepared) {
        return prepared;
    }

    for (usize index = 0; index < saved_.effects.Size(); ++index) {
        const AbilitySavedEffect& effect = saved_.effects[index];
        const AbilityStateLease::Entry* const entry =
            lease_.Find(effect.effect.asset, TypeIdOf<AbilityEffect>());
        // 에셋을 고쳐 즉시 효과가 되었으면 붙일 수 없다.
        const SharedPtr<const AbilityTemplateSet> templates =
            entry != nullptr ? entry->lease.Templates() : SharedPtr<const AbilityTemplateSet>{};
        if (templates && !templates->Effect(AbilityTemplateSet::Root).IsInstant()) {
            if (auto prepared = PrepareEffect(effect, templates, items_[index]); !prepared) {
                return prepared;
            }
        }

        report_.skippedEffects += items_[index].prepared ? 0u : 1u;
    }

    if (auto left = LeaveOutLinked(); !left) {
        return left;
    }

    LimitStacks();
    if (auto linked = PrepareLinks(); !linked) {
        return linked;
    }

    PrepareKitEffects();
    if (auto ordered = OrderKits(); !ordered) {
        return ordered;
    }

    return list_.effects_.TryReserve(list_.effects_.Size() + items_.Size());
}

Result<void>
AbilityStateRestorer::PrepareEffect(const AbilitySavedEffect& saved,
                                    const SharedPtr<const AbilityTemplateSet>& templates,
                                    Item& item) noexcept {
    // 크기를 셈하지 못했거나 넣은 값의 이름을 쓸 수 없으면 그 효과만 뺀다.
    const auto skipOrFail = [](ErrorCode error) noexcept {
        return error == ErrorCode::InvalidArgument || error == ErrorCode::CapacityExceeded
                   ? Result<void>::Success()
                   : Result<void>::Failure(error);
    };
    const auto spec =
        EffectSpecState::TryRestore(templates, saved, state_, report_.skippedTags, *allocator_);
    if (!spec) {
        return skipOrFail(spec.Error());
    }

    const AbilityEffectTemplate& data = spec.Value()->Effect();
    auto made = UniquePtr<ActiveEffect>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ActiveEffect& effect = *made.Value();
    effect.serial = list_.nextSerial_;
    ++list_.nextSerial_;
    effect.reportedStacks = spec.Value()->stackCount;
    auto attachment = UniquePtr<EffectAttachment>::TryMake(*allocator_, state_, spec.Value(),
                                                           effect.serial, *allocator_);
    if (!attachment) {
        return Result<void>::Failure(attachment.Error());
    }

    effect.attachment = Move(attachment.Value());
    auto rules = AttachedRules::TryMake(templates, AbilityTemplateSet::Root, *allocator_);
    if (!rules) {
        return Result<void>::Failure(rules.Error());
    }

    auto abilities = AttachedAbilities::TryMake(templates, AbilityTemplateSet::Root, *allocator_);
    if (!abilities) {
        return Result<void>::Failure(abilities.Error());
    }

    effect.rules = Move(rules.Value());
    effect.abilities = Move(abilities.Value());
    if (auto timed = PrepareTimes(saved, effect); !timed) {
        return skipOrFail(timed.Error());
    }

    const auto slots = list_.MakeSlots(effect, *spec.Value());
    if (!slots) {
        return Result<void>::Failure(slots.Error());
    }

    // 여기부터는 소멸자가 자리를 버린다.
    effect.expirySlot = slots.Value().expiry;
    effect.periodSlot = slots.Value().period;
    const bool conditions = saved.inhibitedByTags && !data.ongoingTags.IsEmpty();
    // 규칙이 없어졌으면 풀어 줄 것도 없다.
    const bool rule = saved.inhibitedByRule && static_cast<bool>(effect.rules);
    effect.inhibitedBy = effect.InhibitedByWith(Inhibition::Conditions, conditions);
    effect.inhibitedBy = effect.InhibitedByWith(Inhibition::Rule, rule);
    effect.released = saved.released || !effect.IsInhibited();
    effect.executesWhenReleased = saved.executesWhenReleased && data.HasPeriod();
    item.prepared = Move(made.Value());
    return Result<void>::Success();
}

Result<void> AbilityStateRestorer::PrepareTimes(const AbilitySavedEffect& saved,
                                                ActiveEffect& effect) const noexcept {
    const EffectSpecState& spec = effect.Spec();
    effect.start = now_;
    if (spec.Effect().durationPolicy == EffectDurationPolicy::Timed) {
        // 0에 가까운 기간을 다시 세는 효과는 한 프레임에 끝없이 끝난다.
        if (saved.hasDuration && IsUsableTime(saved.elapsed, 0.0) &&
            IsUsableTime(saved.duration, 0.0) &&
            IsUsableTime(saved.fullDuration, AbilityMinimumSeconds)) {
            effect.start = now_ - saved.elapsed;
            effect.duration = saved.duration;
            effect.fullDuration = saved.fullDuration;
            // 이미 지난 기간은 지금 끝난다. 지난 시각에 끝내면, 끝날 때 기간을 다시 세는 효과가 그
            // 사이를 모두 센다.
            if (effect.EndTime() < now_) {
                effect.start = now_;
                effect.duration = 0.0;
            }
        } else {
            const auto duration = spec.CalculateDuration(state_);
            if (!duration) {
                return Result<void>::Failure(duration.Error());
            }

            effect.duration = duration.Value();
            effect.fullDuration = duration.Value();
        }
    } else if (IsUsableTime(saved.elapsed, 0.0)) {
        effect.start = now_ - saved.elapsed;
    }

    if (!spec.Effect().HasPeriod()) {
        return Result<void>::Success();
    }

    double untilNext = 0.0;
    if (saved.hasPeriod && IsUsableTime(saved.period, AbilityMinimumSeconds) &&
        IsUsableTime(saved.untilPeriod, 0.0)) {
        effect.period = saved.period;
        untilNext = math::Min(saved.untilPeriod, saved.period);
    } else {
        const auto period = spec.CalculatePeriod();
        if (!period) {
            return Result<void>::Failure(period.Error());
        }

        effect.period = period.Value();
        untilNext = effect.period;
    }

    // 다음 주기의 시각이 now_ + untilNext가 된다(ActiveEffect::NextPeriodTime).
    effect.periodStart = now_ + untilNext;
    effect.periodCount = 0;
    return Result<void>::Success();
}

bool AbilityStateRestorer::IsUsableLink(usize owner, usize position) const noexcept {
    const Array<AbilitySavedLink>& links = saved_.effects[owner].linked;
    const AbilitySavedLink& link = links[position];
    if (link.effect >= items_.Size() || link.effect == owner) {
        return false;
    }

    // 항목과 효과의 짝마다 하나다. 두 번 세면 쌓인 수를 두 번 뺀다.
    for (usize index = 0; index < position; ++index) {
        if (links[index].effect == link.effect && links[index].link == link.link) {
            return false;
        }
    }

    return true;
}

void AbilityStateRestorer::LoseShare(usize effect, uint32 stacks, Array<usize>& leaving) noexcept {
    if (effect >= items_.Size() || !items_[effect].prepared || stacks == 0) {
        return;
    }

    Item& item = items_[effect];
    EffectSpecState& spec = item.prepared->Spec();
    if (stacks < spec.stackCount) {
        spec.stackCount -= stacks;
        item.prepared->reportedStacks = spec.stackCount;
        item.reduced = true;
        return;
    }

    list_.ReleaseSlots(*item.prepared);
    item.prepared.Reset();
    ++report_.skippedEffects;
    // 효과마다 한 번만 들어가므로 자리는 모자라지 않는다.
    (void)leaving.TryPushBack(effect);
}

Result<void> AbilityStateRestorer::LeaveOutLinked() noexcept {
    Array<usize> leaving(*allocator_);
    if (auto reserved = leaving.TryReserve(items_.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < items_.Size(); ++index) {
        if (!items_[index].prepared) {
            (void)leaving.TryPushBack(index);
        }
    }

    LeaveOutKits(leaving);
    for (usize next = 0; next < leaving.Size(); ++next) {
        const usize owner = leaving[next];
        const Array<AbilitySavedLink>& links = saved_.effects[owner].linked;
        for (usize position = 0; position < links.Size(); ++position) {
            if (IsUsableLink(owner, position)) {
                LoseShare(links[position].effect, links[position].stacksToRemove, leaving);
            }
        }
    }

    return Result<void>::Success();
}

void AbilityStateRestorer::LimitStacks() noexcept {
    for (Item& item : items_) {
        if (!item.prepared) {
            continue;
        }

        EffectSpecState& spec = item.prepared->Spec();
        const AbilityEffectTemplate& data = spec.Effect();
        if (data.stacking != EffectStacking::None && data.stackLimit != 0 &&
            spec.stackCount > data.stackLimit) {
            item.overLimit = spec.stackCount - data.stackLimit;
            spec.stackCount = data.stackLimit;
            item.prepared->reportedStacks = spec.stackCount;
            item.reduced = true;
        }
    }
}

Result<void> AbilityStateRestorer::PrepareLinks() noexcept {
    for (usize index = 0; index < items_.Size(); ++index) {
        if (!items_[index].prepared) {
            continue;
        }

        const Array<AbilitySavedLink>& links = saved_.effects[index].linked;
        for (usize position = 0; position < links.Size(); ++position) {
            const AbilitySavedLink& link = links[position];
            if (!IsUsableLink(index, position) || !items_[link.effect].prepared) {
                continue;
            }

            if (auto added = items_[index].prepared->linked.TryPushBack(
                    {items_[link.effect].prepared->serial, link.link, link.stacksToRemove});
                !added) {
                return added;
            }
        }

        // 남은 효과가 이것을 받아들이면 그 효과의 짝도 더 적는다. 그때는 할당하지 않는다.
        for (const UniquePtr<ActiveEffect>& effect : list_.effects_) {
            ActiveEffect& prepared = *items_[index].prepared;
            if (!ActiveEffectList::StacksOn(prepared.Spec(), *effect)) {
                continue;
            }

            if (auto reserved =
                    prepared.linked.TryReserve(prepared.linked.Size() + effect->linked.Size());
                !reserved) {
                return reserved;
            }
        }
    }

    return Result<void>::Success();
}

// --- 바꾸기 ---

void AbilityStateRestorer::RemoveCurrent() noexcept {
    // 끝나는 능력이 자기가 건 효과를 떼거나 태그를 풀 수 있으므로 능력이 먼저다.
    state_.Abilities().RemoveAll();
    if (state_.IsClosed()) {
        return;
    }

    for (const UniquePtr<ActiveEffect>& effect : list_.effects_) {
        effect->linksChosen = false;
    }

    // 여기서 부르는 게임 코드는 효과를 더 붙이지 못하지만 뗄 수는 있다. 남길 효과를 떼면 함께
    // 떨어질 효과의 몫도 없어지므로, 뗄 것이 없을 때까지 다시 센다. 컴포넌트가 떠나면 떠나는 쪽이
    // 모두 지운다.
    for (bool removed = true; removed && !state_.IsClosed();) {
        removed = false;
        MarkKeptEffects();
        for (usize index = 0; index < list_.effects_.Size(); ++index) {
            ActiveEffect& effect = *list_.effects_[index];
            if (effect.removed || effect.keptStacks != 0) {
                continue;
            }

            removed = true;
            list_.Detach(effect, AbilityEffectRemoval::Restored);
            list_.TellRemoval(effect);
            state_.ReleaseEffectWatches(effect.serial);
        }
    }

    if (state_.IsClosed()) {
        return;
    }

    if (TagCountMap* const counts = state_.Tags(); counts != nullptr) {
        // 빼면 목록에서 사라질 수 있어 뒤에서부터 본다.
        for (usize index = counts->Owned().Count(); index > 0; --index) {
            const tags::TagId tag = counts->Owned().Tags()[index - 1];
            (void)counts->Remove(tag, TagGrant::Loose, counts->GrantedCount(tag, TagGrant::Loose));
        }
    }

    state_.StartingAssets().Clear();
    state_.TagEffects().Restart();
}

void AbilityStateRestorer::RestoreTags() noexcept {
    TagCountMap* const counts = state_.Tags();
    for (const AbilitySavedTag& saved : saved_.tags) {
        const tags::TagId tag =
            counts != nullptr ? tags::Resolve(counts->Dictionary(), saved.tag) : tags::TagId{};
        if (!tag.IsValid()) {
            ++report_.skippedTags;
            continue;
        }

        if (saved.count == 0) {
            continue;
        }

        if (auto added = counts->TryAdd(tag, TagGrant::Loose, saved.count); !added) {
            ++report_.skippedTags;
            Log::Error(LogAbilities, "The saved tag {Tag} could not be restored: {Error}",
                       counts->Dictionary().Name(tag), ErrorCodeName(added.Error()));
        }
    }
}

void AbilityStateRestorer::RestoreAttributes() noexcept {
    for (const AbilitySavedAttribute& saved : saved_.attributes) {
        if (!math::IsFinite(saved.baseValue) ||
            !state_.Attributes().RestoreBase(AttributeKey{saved.attribute}, saved.baseValue)) {
            ++report_.skippedAttributes;
        }
    }
}

void AbilityStateRestorer::MoveToEnd(const ActiveEffect& effect) noexcept {
    for (usize index = 0; index < list_.effects_.Size(); ++index) {
        if (list_.effects_[index].Get() == &effect) {
            UniquePtr<ActiveEffect> moved = Move(list_.effects_[index]);
            (void)list_.effects_.TryRemoveAt(index);
            // 방금 뺀 자리가 있다.
            (void)list_.effects_.TryPushBack(Move(moved));
            return;
        }
    }
}

void AbilityStateRestorer::AttachEffects() noexcept {
    MergeKeptEffects();
    for (Item& item : items_) {
        if (item.kept != nullptr) {
            MoveToEnd(*item.kept);
        }

        if (!item.prepared) {
            continue;
        }

        item.effect = item.prepared.Get();
        item.effect->awaitsCues = true;
        // 자리를 잡아 두었다.
        (void)list_.effects_.TryPushBack(Move(item.prepared));
        ++list_.stackRevision_;
        ActiveEffect& effect = *item.effect;
        if (effect.HasDuration()) {
            state_.WorldState()->schedule.Start(effect.expirySlot, effect.EndTime());
        }

        if (effect.HasPeriod()) {
            state_.WorldState()->schedule.Start(effect.periodSlot, effect.NextPeriodTime());
        }
    }

    // 지금 읽는 수치는 다시 세기 전의 것이다. 다시 세면 살아 있는 크기는 따라 바뀐다. 억제된 효과도
    // 셈한다. 풀릴 때 앞의 크기가 있어야 한다.
    for (Item& item : items_) {
        if (item.effect != nullptr) {
            item.calculated = item.effect->Spec().CalculateModifiers(state_, false).IsOk();
            Give(item);
        }
    }
}

void AbilityStateRestorer::Give(Item& item) noexcept {
    if (!item.calculated || item.effect->IsInhibited()) {
        return;
    }

    if (auto given = item.effect->attachment->Give(nullptr); !given) {
        ReportNotRestored(*item.effect, given.Error());
        Drop(item);
    }
}

void AbilityStateRestorer::GiveRemaining() noexcept {
    // 다른 효과의 수치를 읽는 효과는 그 효과가 돌아온 뒤에 셈할 수 있다.
    for (bool progressed = true; progressed;) {
        progressed = false;
        for (Item& item : items_) {
            if (item.effect == nullptr || item.calculated ||
                !item.effect->Spec().CalculateModifiers(state_, false)) {
                continue;
            }

            item.calculated = true;
            progressed = true;
            Give(item);
            (void)state_.EvaluateRestored();
        }
    }

    for (Item& item : items_) {
        if (item.effect == nullptr || item.calculated) {
            continue;
        }

        // 셈하지 못한 변경은 여기서 하나씩 알린다.
        if (auto calculated = item.effect->Spec().CalculateModifiers(state_, true);
            !calculated && calculated.Error() != ErrorCode::InvalidArgument) {
            ReportNotRestored(*item.effect, calculated.Error());
        }

        Drop(item);
    }
}

void AbilityStateRestorer::Drop(Item& item) noexcept {
    ActiveEffect& effect = *item.effect;
    effect.removed = true;
    effect.removal = AbilityEffectRemoval::Restored;
    effect.removalTold = true;
    list_.ReleaseSlots(effect);
    item.effect = nullptr;
    ++report_.skippedEffects;
    for (const ActiveEffect::LinkedEffect& linked : effect.linked) {
        Item* restored = nullptr;
        for (Item& child : items_) {
            if (child.effect != nullptr && child.effect->serial == linked.serial) {
                restored = &child;
            }
        }

        if (restored != nullptr) {
            LoseStacks(*restored, linked.stacksToRemove);
        } else {
            LoseAbsorbed(linked.serial, linked.stacksToRemove);
        }
    }
}

void AbilityStateRestorer::LoseStacks(Item& item, uint32 stacks) noexcept {
    ActiveEffect& effect = *item.effect;
    const bool given = item.calculated && !effect.IsInhibited();
    if (stacks >= effect.Spec().stackCount) {
        if (given) {
            effect.attachment->Take();
        }

        Drop(item);
        return;
    }

    if (stacks == 0) {
        return;
    }

    effect.Spec().stackCount -= stacks;
    effect.reportedStacks = effect.Spec().stackCount;
    item.reduced = true;
    // 아직 셈하지 못했으면 셈할 때 새 수를 쓴다. 다시 셈하지 못하면 앞의 크기가 남고 까닭은 로그에
    // 있다.
    if (item.calculated && effect.attachment->Recalculate() && given) {
        effect.attachment->Push();
    }
}

void AbilityStateRestorer::SettleAttributes() noexcept {
    // 태그 조건이 있는 변경을 지금 태그에 맞춘다. 실패하면 아래에서도 실패한다.
    (void)state_.EvaluateRestored();
    const auto clamped = state_.Attributes().SettleRestored();
    if (clamped) {
        report_.clampedAttributes = clamped.Value();
    } else {
        // 어느 수치가 어긋났는지 모르지만 저장한 대로는 아니다.
        ++report_.skippedAttributes;
        Log::Error(LogAbilities, "Restored attributes could not be recalculated: {Error}",
                   ErrorCodeName(clamped.Error()));
    }

    state_.Attributes().MarkRestored();
}

void AbilityStateRestorer::RefreshMagnitudes() noexcept {
    // 억제되지 않은 효과의 크기는 읽는 수치를 듣고 따라왔다. 주기 효과와 억제된 효과는 듣지 않는다.
    // 남은 효과도 같다.
    for (const UniquePtr<ActiveEffect>& effect : list_.effects_) {
        if (!effect->removed && (effect->HasPeriod() || effect->IsInhibited())) {
            // 셈하지 못하면 앞의 크기가 남고 까닭은 로그에 있다.
            (void)effect->attachment->Recalculate();
        }
    }
}

void AbilityStateRestorer::AttachRules() noexcept {
    for (const Item& item : items_) {
        if (item.effect == nullptr || item.effect->removed || !item.effect->rules) {
            continue;
        }

        ActiveEffect& effect = *item.effect;
        const bool allowed = list_.AttachRules(effect, true);
        if (effect.removed) {
            continue;
        }

        if (auto changed = list_.ChangeInhibition(effect, Inhibition::Rule, !allowed); !changed) {
            Log::Error(LogAbilities, "Ability Effect ({Asset}) stays inhibited: {Error}",
                       effect.Spec().Effect().name, ErrorCodeName(changed.Error()));
        }

        // 억제되지 않은 채 돌아왔어도 규칙은 그것을 아직 모른다.
        list_.TellInhibition(effect);
    }
}

void AbilityStateRestorer::RestoreCues() noexcept {
    // 신호의 크기는 다시 센 수치를 읽는다.
    for (const Item& item : items_) {
        if (item.effect == nullptr || item.effect->removed) {
            continue;
        }

        item.effect->awaitsCues = false;
        if (!item.effect->IsInhibited()) {
            state_.Cues().Restore(item.effect->Spec());
        }
    }
}

void AbilityStateRestorer::TellRestored() noexcept {
    for (const Item& item : items_) {
        if (item.effect == nullptr || item.effect->removed) {
            continue;
        }

        ActiveEffect& effect = *item.effect;
        effect.announced = true;
        effect.reportedInhibited = effect.IsInhibited();
        list_.Raise(AbilityEffectEventKind::Restored, effect);
    }

    // 남은 효과는 쌓인 수가 달라졌을 때만 알린다. 알림을 받는 쪽이 효과를 더 붙일 수 있다.
    for (usize index = 0; index < list_.effects_.Size() && !state_.IsClosed(); ++index) {
        if (list_.effects_[index]->keptStacks != 0) {
            list_.RaiseStacks(*list_.effects_[index]);
        }
    }
}

void AbilityStateRestorer::GiveAbilities() noexcept {
    list_.reviewsAgain_ = true;
    state_.SetRestorePhase(AbilitySystemState::RestorePhase::Giving);
    // 능력이 아직 없으므로 태그가 생길 때 시작하는 능력은 이 알림에 시작하지 않는다.
    state_.Flush();
    // 규칙이 붙는 동안 건 효과도 여기서 능력을 준다.
    for (usize index = 0; index < list_.effects_.Size() && !state_.IsClosed(); ++index) {
        list_.SyncAbilities(*list_.effects_[index]);
    }

    for (usize index = 0; index < saved_.abilities.Size(); ++index) {
        if (state_.IsClosed()) {
            return;
        }

        if (lostAbilities_[index]) {
            ++report_.skippedAbilities;
            continue;
        }

        const AbilitySavedAbility& saved = saved_.abilities[index];
        const auto given = GiveAbility(saved);
        // 받으며 부른 게임 코드가 컴포넌트를 없앴으면 saved_도 사라졌을 수 있다.
        if (state_.IsClosed()) {
            return;
        }

        if (given && given.Value().HasValue()) {
            NoteKitAbility(index, given.Value().Value());
            continue;
        }

        ++report_.skippedAbilities;
        if (!given) {
            Log::Error(LogAbilities, "Ability Definition {Asset} could not be restored: {Error}",
                       saved.definition.asset, ErrorCodeName(given.Error()));
        }
    }
}

Result<Optional<uint64>>
AbilityStateRestorer::GiveAbility(const AbilitySavedAbility& saved) noexcept {
    using Given = Result<Optional<uint64>>;
    const AbilityStateLease::Entry* const entry =
        lease_.Find(saved.definition.asset, TypeIdOf<AbilityDefinition>());
    if (entry == nullptr) {
        // 저장한 에셋이 비었다.
        return Given::Failure(ErrorCode::InvalidArgument);
    }

    const SharedPtr<const AbilityTemplateSet> templates = entry->lease.Templates();
    if (!templates) {
        return Given::Failure(entry->error != ErrorCode::None ? entry->error
                                                              : entry->lease.Error());
    }

    if (!math::IsFinite(saved.level)) {
        return Given::Failure(ErrorCode::InvalidArgument);
    }

    const tags::TagDictionary& dictionary = templates->Dictionary();
    tags::TagIdSet dynamicTags(dictionary, *allocator_);
    if (auto read =
            AbilitySavedValues::ReadTags(saved.dynamicTags, dynamicTags, report_.skippedTags);
        !read) {
        return Given::Failure(read.Error());
    }

    const tags::TagId inputTag = tags::Resolve(dictionary, saved.inputTag);
    report_.skippedTags += !inputTag.IsValid() && !(saved.inputTag == tags::Tag{}) ? 1u : 0u;
    Array<EffectSpecState::CallerValue> callerValues(*allocator_);
    if (auto read = AbilitySavedValues::ReadCallerValues(
            state_.Component(), dictionary, saved.callerValues, callerValues, report_.skippedTags);
        !read) {
        return Given::Failure(read.Error());
    }

    const auto sourceObject =
        AbilitySavedValues::FindObject(state_.Component(), saved.sourceObject);
    if (!sourceObject) {
        return Given::Failure(sourceObject.Error());
    }

    return state_.Abilities().Restore(saved.definition.asset, templates, saved.level,
                                      {.sourceObject = sourceObject.Value(),
                                       .dynamicTags = dynamicTags.Tags(),
                                       .removeAfterActivation = saved.removeAfterActivation,
                                       .inputTag = inputTag},
                                      callerValues.View());
}

} // namespace rocks::detail
