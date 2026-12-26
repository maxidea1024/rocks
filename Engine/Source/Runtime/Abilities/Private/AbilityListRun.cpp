#include "AbilityList.h"
#include "AbilityListScopes.h"
#include "AbilitySystemState.h"
#include "AbilityTrace.h"
#include "AttributeSolver.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <World/World.h>

// 능력의 시작, 끝, 취소, 막기다(Docs/Design/Abilities 6.4절, 6.8절). 비용과 재사용 대기는
// AbilityListCosts.cpp에 있다.
namespace rocks::detail {

namespace {

// tags를 모두 더하거나 하나도 더하지 않는다.
Result<void> AddAllTags(TagCountMap& counts, const tags::TagIdSet& tags, TagGrant grant) noexcept {
    const Span<const tags::TagId> list = tags.Tags();
    for (usize index = 0; index < list.Size(); ++index) {
        if (auto added = counts.TryAdd(list[index], grant); !added) {
            while (index != 0) {
                --index;
                (void)counts.Remove(list[index], grant);
            }

            return added;
        }
    }

    return Result<void>::Success();
}

// 반환: 더한 적이 없어 빼지 못한 태그의 수다.
uint32 RemoveAllTags(TagCountMap& counts, const tags::TagIdSet& tags, TagGrant grant) noexcept {
    uint32 missing = 0;
    for (const tags::TagId tag : tags.Tags()) {
        missing += counts.Remove(tag, grant) == 0 ? 1u : 0u;
    }

    return missing;
}

} // namespace

// --- 시작 ---

Result<AbilityActivation> AbilityList::Activate(uint64 serial,
                                                const StartRequest& request) noexcept {
    using Activated = Result<AbilityActivation>;
    if (auto usable = CheckUse(); !usable) {
        return Activated::Failure(usable.Error());
    }

    const SharedPtr<AbilityGrant> grant = FindShared(serial, false);
    if (!grant || grant->IsLeaving()) {
        return Activated::Failure(ErrorCode::NotFound);
    }

    const Lock lock(*this);
    return Start(grant, request);
}

Result<AbilityActivation> AbilityList::ActivateDefinition(AssetId asset) noexcept {
    using Activated = Result<AbilityActivation>;
    if (auto usable = CheckUse(); !usable) {
        return Activated::Failure(usable.Error());
    }

    for (const SharedPtr<AbilityGrant>& grant : grants_) {
        if (grant->asset == asset && !grant->IsLeaving()) {
            return Activate(grant->serial);
        }
    }

    return Activated::Failure(ErrorCode::NotFound);
}

Result<uint32> AbilityList::ActivateByTags(const tags::TagIdSet& tags) noexcept {
    using Activated = Result<uint32>;
    if (auto usable = CheckUse(); !usable) {
        return Activated::Failure(usable.Error());
    }

    // 빈 집합은 모든 능력에 맞는다. 데이터에서 태그가 빠졌다고 모두 시작하지 않는다.
    if (tags.IsEmpty()) {
        return Activated::Success(0);
    }

    // 하나가 시작하며 바뀐 것과 상관없이 지금 맞는 것만 시작한다.
    Array<SharedPtr<AbilityGrant>> matching(*allocator_);
    for (const SharedPtr<AbilityGrant>& grant : grants_) {
        if (grant->prepared && grant->tags.HasAll(tags)) {
            if (auto added = matching.TryPushBack(SharedPtr<AbilityGrant>(grant)); !added) {
                return Activated::Failure(added.Error());
            }
        }
    }

    const Lock lock(*this);
    uint32 started = 0;
    for (const SharedPtr<AbilityGrant>& grant : matching) {
        if (grant->gone || grant->IsLeaving()) {
            continue;
        }

        started += StartAndReport(grant, {}) ? 1u : 0u;
    }

    return Activated::Success(started);
}

bool AbilityList::StartAndReport(const SharedPtr<AbilityGrant>& grant,
                                 const StartRequest& request) noexcept {
    const auto activated = Start(grant, request);
    grant->startFailed = !activated;
    if (!activated && IsKept(*grant)) {
        ReportGrant(*grant, ErrorCodeName(activated.Error()));
    }

    return activated && activated.Value().IsStarted();
}

uint32 AbilityList::StartFirmness(const AbilityGrant& grant, AbilityStartCause cause) noexcept {
    if (cause == AbilityStartCause::Input && StartsWhileHeld(grant)) {
        return 0;
    }

    return cause == AbilityStartCause::TagPresent ? 1 : 2;
}

Result<void> AbilityList::StartLater(const SharedPtr<AbilityGrant>& grant,
                                     const StartRequest& request) noexcept {
    const bool whilePresent = request.cause == AbilityStartCause::TagPresent;
    if (grant->restarting) {
        return Result<void>::Success();
    }

    Change* const waiting = grant->startWaiting ? FindWaitingStart(*grant) : nullptr;
    const bool replaces = waiting != nullptr && StartFirmness(*grant, waiting->cause) <
                                                    StartFirmness(*grant, request.cause);
    if (grant->startWaiting && !replaces) {
        return Result<void>::Success();
    }

    Change change;
    change.kind = Change::Kind::Start;
    change.grant = grant;
    change.cause = request.cause;
    if (request.event != nullptr && !whilePresent) {
        auto copied = request.event->TryClone(*allocator_);
        if (!copied) {
            return Result<void>::Failure(copied.Error());
        }

        auto made = UniquePtr<AbilityEventData>::TryMake(*allocator_, Move(copied.Value()));
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        change.event = Move(made.Value());
    }

    if (replaces) {
        waiting->cause = change.cause;
        waiting->event = Move(change.event);
        return Result<void>::Success();
    }

    if (auto queued = Queue(Move(change)); !queued) {
        return queued;
    }

    grant->startWaiting = true;
    return Result<void>::Success();
}

AbilityActivation AbilityList::Refuse(const AbilityGrant& grant, AbilityStartCause cause,
                                      AbilityFailure failure) noexcept {
    const tags::TagId tag = AbilityFailureTag(blocks_.Value().Dictionary(), failure);
    return Refuse(grant, cause, failure, Span<const tags::TagId>(&tag, tag.IsValid() ? 1u : 0u));
}

AbilityActivation AbilityList::Refuse(const AbilityGrant& grant, AbilityStartCause cause,
                                      AbilityFailure failure,
                                      Span<const tags::TagId> reasons) noexcept {
    Log::Debug(LogAbilities, "Ability {Asset} did not start: {Failure}", grant.asset,
               AbilityFailureName(failure));
    Notify(
        {.kind = AbilityEventKind::Failed, .cause = cause, .failure = failure, .reasons = reasons},
        grant);
    return {.outcome = AbilityActivationOutcome::Refused, .failure = failure};
}

AbilityFailure AbilityList::CheckState(const AbilityGrant& grant) const noexcept {
    if (!grant.prepared) {
        return AbilityFailure::NotReady;
    }

    if (owner_.Component().AvatarActor().IsNull()) {
        return AbilityFailure::NoAvatar;
    }

    if (inhibited_) {
        return AbilityFailure::Inhibited;
    }

    return BlocksItself(grant) ? AbilityFailure::AlreadyActive : AbilityFailure::None;
}

bool AbilityList::BlocksItself(const AbilityGrant& grant) noexcept {
    // 한 번 돌고 빠질 능력은 도는 동안 또 시작하지 않는다.
    return grant.removeAfterActivation ? grant.IsActive()
                                       : grant.primary->IsActive() && !grant.Definition().retrigger;
}

bool AbilityList::MustWait(const AbilityGrant& grant) const noexcept {
    if (grant.Definition().instancing != AbilityInstancing::PerActor) {
        return !grant.granted;
    }

    const AbilityInstance& primary = *grant.primary;
    return primary.calls != 0 || primary.waitsForScripts ||
           (primary.isScript && primary.IsActive() && world_->world.InScriptEntry());
}

AbilityFailure AbilityList::CheckRequirements(const tags::ResolvedTagRequirements& requirements,
                                              const tags::TagIdSet& tags) noexcept {
    if (tags.HasAny(requirements.Ignored())) {
        return AbilityFailure::TagsBlocked;
    }

    return requirements.Matches(tags) ? AbilityFailure::None : AbilityFailure::TagsMissing;
}

AbilityFailure AbilityList::CheckTags(const AbilityGrant& grant,
                                      const StartRequest& request) const noexcept {
    if (IsBlocked(grant.tags)) {
        return AbilityFailure::TagsBlocked;
    }

    // 사전이 있는 World라 태그의 수도 있다.
    const AbilityDefinitionTemplate& data = grant.Definition();
    const AbilityFailure failure = CheckRequirements(data.activation, owner_.Tags()->Owned());
    // 태그로 시작할 때는 상대가 없다.
    const bool hasSides = request.event != nullptr &&
                          request.cause != AbilityStartCause::TagAdded &&
                          request.cause != AbilityStartCause::TagPresent;
    return failure == AbilityFailure::None && hasSides ? CheckEventTags(data, *request.event)
                                                       : failure;
}

Result<AbilityFailure> AbilityList::Ask(const AbilityGrant& grant, const AbilityEventData* event,
                                        AbilityActivationReasons& reasons) noexcept {
    using Asked = Result<AbilityFailure>;
    if (auto added =
            reasons.Add(AbilityFailureTag(blocks_.Value().Dictionary(), AbilityFailure::Rejected));
        !added) {
        return Asked::Failure(added.Error());
    }

    const AbilityActivationContext context{HandleOf(grant), event};
    bool accepted = false;
    bool called = false;
    {
        const AttributeSolver::Calculation calculating;
        called = Call(*grant.primary, [&](Ability& ability) noexcept {
            accepted = ability.CanActivate(context, reasons);
        });
    }

    AttributeSolver::FlushWaiting();
    if (!called) {
        return Asked::Failure(ErrorCode::Destroyed);
    }

    return Asked::Success(accepted ? AbilityFailure::None : AbilityFailure::Rejected);
}

Result<AbilityFailure> AbilityList::CheckConditions(const AbilityGrant& grant,
                                                    const StartRequest& request,
                                                    AbilityActivationReasons& reasons,
                                                    bool report) noexcept {
    using Checked = Result<AbilityFailure>;
    auto priced = CheckPrices(grant, report);
    if (!priced || priced.Value() != AbilityFailure::None) {
        return priced;
    }

    if (const AbilityFailure failure = CheckTags(grant, request); failure != AbilityFailure::None) {
        return Checked::Success(failure);
    }

    if (IsInputBlocked(grant.inputTag)) {
        return Checked::Success(AbilityFailure::InputBlocked);
    }

    auto asked = Ask(grant, request.event, reasons);
    // 묻는 동안 미룬 알림이 능력을 빼거나 빼기로 할 수 있다.
    return asked && !IsKept(grant) ? Checked::Failure(ErrorCode::NotFound) : Move(asked);
}

Result<AbilityFailure> AbilityList::CanActivate(uint64 serial) noexcept {
    using Checked = Result<AbilityFailure>;
    if (auto usable = CheckUse(); !usable) {
        return Checked::Failure(usable.Error());
    }

    const SharedPtr<AbilityGrant> grant = FindShared(serial, false);
    if (!grant || grant->IsLeaving()) {
        return Checked::Failure(ErrorCode::NotFound);
    }

    if (const AbilityFailure failure = CheckState(*grant); failure != AbilityFailure::None) {
        return Checked::Success(failure);
    }

    const Lock lock(*this);
    const Using use(grant->primary);
    AbilityActivationReasons reasons(*allocator_);
    // 화면은 프레임마다 묻는다. 데이터의 잘못은 시작할 때 알린다.
    return CheckConditions(*grant, {}, reasons, false);
}

Result<AbilityActivation> AbilityList::Start(const SharedPtr<AbilityGrant>& grant,
                                             const StartRequest& request) noexcept {
    using Activated = Result<AbilityActivation>;
    const Nesting nesting(*world_);
    if (nesting.IsTooDeep()) {
        // 알리지 않는다. 실패를 듣고 또 시작시키는 감시자가 고리라면 알림이 고리를 잇는다.
        ReportGrant(*grant, "abilities and effects start each other too deep");
        TraceAbility(owner_,
                     {.kind = AbilityEventKind::Failed,
                      .cause = request.cause,
                      .failure = AbilityFailure::Rejected},
                     *grant);
        return Activated::Success(
            {.outcome = AbilityActivationOutcome::Refused, .failure = AbilityFailure::Rejected});
    }

    if (const AbilityFailure failure = CheckState(*grant); failure != AbilityFailure::None) {
        const bool byItself = request.cause == AbilityStartCause::Passive ||
                              request.cause == AbilityStartCause::TagPresent;
        if (failure == AbilityFailure::Inhibited && byItself) {
            grant->heldBack = true;
        }

        return Activated::Success(Refuse(*grant, request.cause, failure));
    }

    if (MustWait(*grant)) {
        // 스크립트가 도는 능력을 다시 시작시켰다. 그 스크립트가 이 능력의 것일 수 있다.
        auto waiting = grant->primary->calls == 0 && !grant->primary->waitsForScripts
                           ? WaitForScripts(grant->primary)
                           : Result<void>::Success();
        waiting = waiting ? StartLater(grant, request) : Move(waiting);
        return waiting ? Activated::Success({.outcome = AbilityActivationOutcome::Deferred})
                       : Activated::Failure(waiting.Error());
    }

    // 이 함수가 끝날 때까지 같은 객체를 다시 시작하지 않는다.
    const Using use(grant->primary);
    AbilityActivationReasons reasons(*allocator_);
    const auto checked = CheckConditions(*grant, request, reasons, true);
    if (!checked) {
        return Activated::Failure(checked.Error());
    }

    if (checked.Value() != AbilityFailure::None) {
        return Activated::Success(
            checked.Value() == AbilityFailure::Rejected
                ? Refuse(*grant, request.cause, checked.Value(), reasons.Tags())
                : Refuse(*grant, request.cause, checked.Value()));
    }

    auto instance = InstanceToRun(grant);
    return instance ? Run(grant, instance.Value(), request) : Activated::Failure(instance.Error());
}

Result<SharedPtr<AbilityInstance>>
AbilityList::InstanceToRun(const SharedPtr<AbilityGrant>& grant) noexcept {
    using Found = Result<SharedPtr<AbilityInstance>>;
    if (grant->Definition().instancing == AbilityInstancing::PerActor) {
        // retrigger다. 앞의 시작을 끝낸다. 끝나면서 스스로를 다시 시작시키면 지금 하려는 시작으로
        // 된다.
        grant->restarting = true;
        EndNow(grant->primary, false);
        grant->restarting = false;
        // 앞의 것이 끝나며 자기를 준 효과를 뗄 수 있다.
        return grant->gone || grant->IsLeaving()
                   ? Found::Failure(ErrorCode::NotFound)
                   : Found::Success(SharedPtr<AbilityInstance>(grant->primary));
    }

    if (auto reserved = grant->executions.TryReserve(grant->executions.Size() + 1); !reserved) {
        return Found::Failure(reserved.Error());
    }

    return MakeInstance(*grant);
}

Result<AbilityActivation> AbilityList::Run(const SharedPtr<AbilityGrant>& grant,
                                           const SharedPtr<AbilityInstance>& instance,
                                           const StartRequest& request) noexcept {
    using Activated = Result<AbilityActivation>;
    const Using use(instance);
    const AbilityDefinitionTemplate& data = grant->Definition();
    instance->run = ++lastRun_;
    instance->phase = Phase::Starting;
    instance->announced = false;
    instance->cancelled = false;
    instance->cancelable = true;
    if (instance.Get() != grant->primary.Get()) {
        // 자리는 InstanceToRun이 잡았다.
        (void)grant->executions.TryPushBack(SharedPtr<AbilityInstance>(instance));
    }

    Array<Running> cancelled(*allocator_);
    const auto held = [&]() noexcept -> Result<void> {
        if (auto collected =
                CollectRunning(&data.cancelAbilities, nullptr, grant->serial, cancelled);
            !collected) {
            return collected;
        }

        if (auto tagged = HoldTags(*instance, data); !tagged) {
            return tagged;
        }

        return HoldBlocks(*instance, data);
    }();
    if (!held) {
        EndNow(instance, true);
        return Activated::Failure(held.Error());
    }

    CancelWaitingGrants(&data.cancelAbilities, nullptr);
    (void)CancelAll(cancelled);
    owner_.Flush();
    if (grant->IsLeaving()) {
        // 위에서 부른 게임 코드가 이 능력을 준 효과를 뗐다. 아직 시작하지 않은 것이다.
        EndNow(instance, true);
    }

    if (instance->phase != Phase::Starting) {
        return Activated::Success(Refuse(*grant, request.cause, AbilityFailure::Cancelled));
    }

    instance->announced = true;
    Notify({.kind = AbilityEventKind::Activated, .cause = request.cause}, *grant);
    if (grant->leaving == AbilityGrant::Leaving::Now) {
        EndNow(instance, true);
    }

    if (instance->phase != Phase::Starting) {
        return Activated::Success(
            {.outcome = AbilityActivationOutcome::Refused, .failure = AbilityFailure::Cancelled});
    }

    instance->phase = Phase::Running;
    instance->commits = true;
    instance->heardPress = grant->inputPressed;
    const AbilityActivationContext context{HandleOf(*grant), request.event};
    if (!Call(*instance, [&](Ability& ability) noexcept { ability.OnActivate(context); })) {
        EndNow(instance, true);
        return Activated::Failure(ErrorCode::Destroyed);
    }

    return Activated::Success({.outcome = AbilityActivationOutcome::Started});
}

// --- 끝 ---

void AbilityList::EndNow(const SharedPtr<AbilityInstance>& instance, bool cancelled) noexcept {
    if (!instance->IsActive()) {
        return;
    }

    const Using use(instance);
    const bool hasRun = instance->phase == Phase::Running;
    instance->phase = Phase::Ending;
    instance->cancelled = cancelled;
    instance->endDue = hasRun;
    TellEnd(instance);
    FinishEnd(instance);
}

void AbilityList::TellEnd(const SharedPtr<AbilityInstance>& instance) noexcept {
    if (!instance->endDue) {
        return;
    }

    const Using use(instance);
    // 끝나는 task가 부른 게임 코드가 컴포넌트를 World에서 빼면, 안쪽이 나머지를 하고 바깥은
    // endDue를 보고 그만둔다.
    EndTasks(*instance);
    if (!instance->endDue) {
        return;
    }

    instance->endDue = false;
    CancelScriptWaits(*instance);
    (void)Call(*instance, [&](Ability& ability) noexcept { ability.OnEnd(instance->cancelled); });
    instance->commits = false;
    instance->scriptObjects.Clear();
    SettleEndedScript(instance);
}

void AbilityList::FinishEnd(const SharedPtr<AbilityInstance>& instance) noexcept {
    if (instance->phase != Phase::Ending) {
        return;
    }

    TellEnd(instance);
    if (instance->phase != Phase::Ending) {
        return;
    }

    ReleaseHolds(*instance);
    // Ended를 받는 쪽은 태그가 풀린 뒤의 수치와 효과를 본다.
    owner_.Flush();
    // 태그를 듣는 쪽이 능력을 빼거나 컴포넌트를 World에서 빼면 그쪽이 나머지를 했다.
    if (instance->phase != Phase::Ending) {
        return;
    }

    // Ended를 받는 쪽도 컴포넌트를 뺄 수 있으므로 정리를 모두 마친 뒤에 알린다.
    instance->phase = Phase::Idle;
    const SharedPtr<AbilityGrant> grant = instance->grant->SharedFromThis();
    if (instance.Get() != grant->primary.Get()) {
        for (usize index = 0; index < grant->executions.Size(); ++index) {
            if (grant->executions[index].Get() == instance.Get()) {
                (void)grant->executions.TryRemoveAt(index);
                break;
            }
        }

        ReleaseInstance(*instance);
    }

    const bool announced = instance->announced;
    instance->announced = false;
    if (announced && grant->removeAfterActivation) {
        grant->Leave(AbilityGrant::Leaving::WhenEnded);
    }

    if ((grant->IsLeaving() || grant->nextTemplates) && !grant->IsActive()) {
        hasEnded_ = true;
    }

    if (announced) {
        Notify({.kind = AbilityEventKind::Ended, .cancelled = instance->cancelled}, *grant);
    }
}

Result<void> AbilityList::End(AbilityInstance& instance, bool cancelled) noexcept {
    if (AttributeSolver::IsSolving()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!instance.IsActive()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (cancelled && !instance.cancelable) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const Lock lock(*this);
    EndNow(instance.SharedFromThis(), cancelled);
    return Result<void>::Success();
}

void AbilityList::Abort(AbilityInstance& instance, uint64 run) noexcept {
    if (instance.run == run && instance.IsActive()) {
        const Lock lock(*this);
        EndNow(instance.SharedFromThis(), true);
    }
}

Result<void> AbilityList::SetCancelable(AbilityInstance& instance, bool cancelable) noexcept {
    if (AttributeSolver::IsSolving()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!instance.IsActive()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    instance.cancelable = cancelable;
    return Result<void>::Success();
}

Result<void> AbilityList::SetBlocking(AbilityInstance& instance, bool blocking) noexcept {
    if (AttributeSolver::IsSolving()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!instance.IsActive()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (blocking) {
        return HoldBlocks(instance, instance.grant->Definition());
    }

    ReleaseBlocks(instance, instance.grant->Definition());
    return Result<void>::Success();
}

// --- 취소 ---

Result<uint32> AbilityList::Cancel(uint64 serial) noexcept {
    using Cancelled = Result<uint32>;
    if (auto usable = CheckUse(); !usable) {
        return Cancelled::Failure(usable.Error());
    }

    const SharedPtr<AbilityGrant> grant = FindShared(serial, false);
    if (!grant) {
        return Cancelled::Failure(ErrorCode::NotFound);
    }

    Array<Running> running(*allocator_);
    if (auto collected = CollectRunning(*grant, running); !collected) {
        return Cancelled::Failure(collected.Error());
    }

    const Lock lock(*this);
    return Cancelled::Success(CancelAll(running));
}

Result<uint32> AbilityList::CancelMatching(const tags::TagIdSet* with,
                                           const tags::TagIdSet* without, uint64 ignored) noexcept {
    using Cancelled = Result<uint32>;
    if (auto usable = CheckUse(); !usable) {
        return Cancelled::Failure(usable.Error());
    }

    Array<Running> running(*allocator_);
    if (auto collected = CollectRunning(with, without, ignored, running); !collected) {
        return Cancelled::Failure(collected.Error());
    }

    const Lock lock(*this);
    CancelWaitingGrants(with, without);
    return Cancelled::Success(CancelAll(running));
}

void AbilityList::CancelWaitingGrants(const tags::TagIdSet* with,
                                      const tags::TagIdSet* without) noexcept {
    for (const Change& change : changes_) {
        // 읽고 있는 능력은 잠그지 않았어도 아직 돌지 않는다.
        if (change.kind != Change::Kind::Give || !change.grant->templates) {
            continue;
        }

        AbilityGrant& grant = *change.grant;
        const auto hasAny = [&](const tags::TagIdSet& tags) noexcept {
            return grant.tags.HasAny(tags) || grant.Definition().abilityTags.HasAny(tags);
        };
        const bool matches =
            (with == nullptr || hasAny(*with)) && (without == nullptr || !hasAny(*without));
        grant.startCancelled = grant.startCancelled || matches;
    }
}

Result<void> AbilityList::CollectRunning(const AbilityGrant& grant,
                                         Array<Running>& out) const noexcept {
    const auto add = [&](const SharedPtr<AbilityInstance>& instance) noexcept {
        return instance && instance->IsActive()
                   ? out.TryPushBack(Running{SharedPtr<AbilityInstance>(instance), instance->run})
                   : Result<void>::Success();
    };
    if (auto added = add(grant.primary); !added) {
        return added;
    }

    for (const SharedPtr<AbilityInstance>& instance : grant.executions) {
        if (auto added = add(instance); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AbilityList::CollectRunning(const tags::TagIdSet* with, const tags::TagIdSet* without,
                                         uint64 ignored, Array<Running>& out) const noexcept {
    for (const SharedPtr<AbilityGrant>& grant : grants_) {
        const bool matches = grant->serial != ignored &&
                             (with == nullptr || grant->tags.HasAny(*with)) &&
                             (without == nullptr || !grant->tags.HasAny(*without));
        if (!matches) {
            continue;
        }

        if (auto collected = CollectRunning(*grant, out); !collected) {
            return collected;
        }
    }

    return Result<void>::Success();
}

uint32 AbilityList::CancelAll(const Array<Running>& running) noexcept {
    uint32 cancelled = 0;
    for (const Running& item : running) {
        const AbilityInstance& instance = *item.instance;
        if (instance.run == item.run && instance.IsActive() && instance.cancelable) {
            EndNow(item.instance, true);
            ++cancelled;
        }
    }

    return cancelled;
}

// --- 막기 ---

Result<void> AbilityList::SetInhibited(bool inhibited) noexcept {
    if (AttributeSolver::IsSolving()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const bool released = inhibited_ && !inhibited;
    inhibited_ = inhibited;
    if (!released || closed_) {
        return Result<void>::Success();
    }

    // 막힌 동안 스스로 시작하려던 것들이다. 시작한 능력이 다시 막으면 남은 것은 또 적힌다.
    const Lock lock(*this);
    for (usize index = 0; index < grants_.Size(); ++index) {
        const SharedPtr<AbilityGrant> grant = grants_[index];
        if (grant->heldBack) {
            grant->heldBack = false;
            StartSelf(grant);
        }
    }

    return Result<void>::Success();
}

Result<void> AbilityList::CheckBlocks() const noexcept {
    if (!blocks_.HasValue()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return AttributeSolver::IsSolving() ? Result<void>::Failure(ErrorCode::Busy)
                                        : Result<void>::Success();
}

bool AbilityList::IsBlocked(const tags::TagIdSet& tags) const noexcept {
    return blocks_.HasValue() && tags.HasAny(blocks_.Value().Owned());
}

Result<void> AbilityList::Block(const tags::TagIdSet& tags) noexcept {
    if (auto usable = CheckBlocks(); !usable) {
        return usable;
    }

    auto added = AddAllTags(blocks_.Value(), tags, TagGrant::Loose);
    (void)blocks_.Value().DropChanges();
    return added;
}

Result<uint32> AbilityList::Unblock(const tags::TagIdSet& tags) noexcept {
    if (auto usable = CheckBlocks(); !usable) {
        return Result<uint32>::Failure(usable.Error());
    }

    const uint32 missing = RemoveAllTags(blocks_.Value(), tags, TagGrant::Loose);
    (void)blocks_.Value().DropChanges();
    return Result<uint32>::Success(missing);
}

Result<void> AbilityList::BlockFromEffect(const tags::TagIdSet& tags) noexcept {
    if (!blocks_.HasValue()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto added = AddAllTags(blocks_.Value(), tags, TagGrant::Effect);
    (void)blocks_.Value().DropChanges();
    return added;
}

void AbilityList::UnblockFromEffect(const tags::TagIdSet& tags) noexcept {
    (void)RemoveAllTags(blocks_.Value(), tags, TagGrant::Effect);
    (void)blocks_.Value().DropChanges();
}

Result<void> AbilityList::HoldTags(AbilityInstance& instance,
                                   const AbilityDefinitionTemplate& data) noexcept {
    auto added = AddAllTags(*owner_.Tags(), data.ownedTags, TagGrant::Ability);
    instance.holdsTags = added.IsOk();
    return added;
}

Result<void> AbilityList::HoldBlocks(AbilityInstance& instance,
                                     const AbilityDefinitionTemplate& data) noexcept {
    if (instance.holdsBlocks) {
        return Result<void>::Success();
    }

    auto added = AddAllTags(blocks_.Value(), data.blockAbilities, TagGrant::Ability);
    (void)blocks_.Value().DropChanges();
    instance.holdsBlocks = added.IsOk();
    return added;
}

void AbilityList::ReleaseBlocks(AbilityInstance& instance,
                                const AbilityDefinitionTemplate& data) noexcept {
    if (instance.holdsBlocks) {
        instance.holdsBlocks = false;
        (void)RemoveAllTags(blocks_.Value(), data.blockAbilities, TagGrant::Ability);
        (void)blocks_.Value().DropChanges();
    }
}

void AbilityList::ReleaseHolds(AbilityInstance& instance) noexcept {
    const AbilityDefinitionTemplate& data = instance.grant->Definition();
    if (instance.holdsTags) {
        instance.holdsTags = false;
        (void)RemoveAllTags(*owner_.Tags(), data.ownedTags, TagGrant::Ability);
    }

    ReleaseBlocks(instance, data);
}

} // namespace rocks::detail
