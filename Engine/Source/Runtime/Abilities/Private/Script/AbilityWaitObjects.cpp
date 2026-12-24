// Sparks가 듣는 기다리기 객체들이다(Docs/Design/Abilities 9.5절). AbilityScriptWaits가 만든다.
#include "../AbilityInstance.h"
#include "AbilityScriptCall.h"
#include "AbilityScriptNotices.h"
#include "AbilityScriptValues.h"
#include "AbilityWaitRecord.h"

#include <Abilities/Script/AbilityAttributeWait.h>
#include <Abilities/Script/AbilityConfirmWait.h>
#include <Abilities/Script/AbilityEffectRemovedWait.h>
#include <Abilities/Script/AbilityEffectWait.h>
#include <Abilities/Script/AbilityEventWait.h>
#include <Abilities/Script/AbilityInputWait.h>
#include <Abilities/Script/AbilityMoveWait.h>
#include <Abilities/Script/AbilityMovementWait.h>
#include <Abilities/Script/AbilityRepeatWait.h>
#include <Abilities/Script/AbilityStateWait.h>
#include <Abilities/Script/AbilityTagCountWait.h>
#include <Abilities/Script/AbilityTargetsWait.h>
#include <Abilities/Script/AbilityTouchWait.h>
#include <Abilities/Script/AbilityUseWait.h>
#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Tasks/WaitTargetsTask.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>

namespace rocks {

namespace {

using Values = detail::AbilityScriptValues;

constexpr detail::AbilityScriptCall WaitCall(StringView type, StringView function) noexcept {
    return {type, function};
}

} // namespace

// --- AbilityWait ---

AbilityWait::AbilityWait(Allocator& allocator) noexcept : next(allocator), finished(allocator) {
}

AbilityWait::~AbilityWait() noexcept = default;

void AbilityWait::Cancel() noexcept {
    if (const SharedPtr<detail::AbilityWaitRecord> record = record_.Lock()) {
        record->Cancel();
    }
}

int32 AbilityWait::TakeCount() noexcept {
    const uint32 taken = count_;
    count_ = 0;
    return static_cast<int32>(taken);
}

SharedPtr<GameplayTask> AbilityWait::RunningTask() const noexcept {
    const SharedPtr<detail::AbilityWaitRecord> record = record_.Lock();
    return record ? record->task.Lock() : SharedPtr<GameplayTask>();
}

SharedPtr<detail::AbilityInstance> AbilityWait::ResultOwner() const noexcept {
    SharedPtr<detail::AbilityInstance> owner = owner_.Lock();
    const bool isSameRun =
        owner && owner->run == run_ && owner->phase == detail::AbilityInstance::Phase::Running;
    return isSameRun ? Move(owner) : SharedPtr<detail::AbilityInstance>();
}

// --- AbilityRepeatWait ---

AbilityRepeatWait::AbilityRepeatWait(Allocator& allocator) noexcept
    : AbilityWait(allocator), results_(allocator) {
}

AbilityRepeatWait::~AbilityRepeatWait() noexcept = default;

int32 AbilityRepeatWait::Index() const noexcept {
    const RepeatStep* const last = results_.Last();
    return last != nullptr ? static_cast<int32>(last->index) : 0;
}

bool AbilityRepeatWait::IsLast() const noexcept {
    const RepeatStep* const last = results_.Last();
    return last != nullptr && last->isLast;
}

Array<RepeatStep> AbilityRepeatWait::TakeSteps() noexcept {
    return results_.Take();
}

// --- AbilityEventWait ---

AbilityEventWait::AbilityEventWait(Allocator& allocator) noexcept
    : AbilityWait(allocator), results_(allocator) {
}

AbilityEventWait::~AbilityEventWait() noexcept = default;

AbilityScriptEvent AbilityEventWait::LastEvent() const noexcept {
    AbilityScriptEvent made(results_.GetAllocator());
    const AbilityEventData* const last = results_.Last();
    if (last == nullptr) {
        return made;
    }

    if (auto read = Values::FromEvent(*UsedWorld(), *last, ResultOwner(), made); !read) {
        WaitCall("AbilityEventWait", "Event").Warn(read.Error());
        return AbilityScriptEvent(results_.GetAllocator());
    }

    return made;
}

Array<AbilityScriptEvent> AbilityEventWait::TakeEvents() noexcept {
    Array<AbilityScriptEvent> made(results_.GetAllocator());
    const Array<AbilityEventData> taken = results_.Take();
    auto copied = made.TryReserve(taken.Size());
    for (usize index = 0; copied && index < taken.Size(); ++index) {
        AbilityScriptEvent event(results_.GetAllocator());
        copied = Values::FromEvent(*UsedWorld(), taken[index], ResultOwner(), event);
        if (copied) {
            copied = made.TryPushBack(Move(event));
        }
    }

    // 만들지 못한 뒤의 것은 버린다.
    (void)WaitCall("AbilityEventWait", "TakeEvents").Check(copied);
    return made;
}

// --- AbilityTagCountWait ---

AbilityTagCountWait::AbilityTagCountWait(Allocator& allocator) noexcept
    : AbilityWait(allocator), results_(allocator) {
}

AbilityTagCountWait::~AbilityTagCountWait() noexcept = default;

int32 AbilityTagCountWait::Count() const noexcept {
    const int32* const last = results_.Last();
    return last != nullptr ? *last : 0;
}

Array<int32> AbilityTagCountWait::TakeCounts() noexcept {
    return results_.Take();
}

// --- AbilityAttributeWait ---

AbilityAttributeWait::AbilityAttributeWait(Allocator& allocator) noexcept
    : AbilityWait(allocator), results_(allocator) {
}

AbilityAttributeWait::~AbilityAttributeWait() noexcept = default;

float AbilityAttributeWait::Old() const noexcept {
    const AttributeChange* const last = results_.Last();
    return last != nullptr ? last->old : 0.0f;
}

float AbilityAttributeWait::Now() const noexcept {
    const AttributeChange* const last = results_.Last();
    return last != nullptr ? last->now : 0.0f;
}

Array<AttributeChange> AbilityAttributeWait::TakeChanges() noexcept {
    return results_.Take();
}

// --- AbilityEffectWait ---

AbilityEffectWait::AbilityEffectWait(Allocator& allocator) noexcept
    : AbilityWait(allocator), results_(allocator) {
}

AbilityEffectWait::~AbilityEffectWait() noexcept = default;

AbilityEffectNotice AbilityEffectWait::Notice() const noexcept {
    const AbilityEffectNotice* const last = results_.Last();
    return last != nullptr ? detail::AbilityScriptNotices::Copy(*UsedWorld(), *last)
                           : AbilityEffectNotice(results_.GetAllocator());
}

Array<AbilityEffectNotice> AbilityEffectWait::TakeNotices() noexcept {
    return results_.Take();
}

// --- AbilityEffectRemovedWait ---

AbilityEffectRemovedWait::AbilityEffectRemovedWait(Allocator& allocator) noexcept
    : AbilityWait(allocator), results_(allocator) {
}

AbilityEffectRemovedWait::~AbilityEffectRemovedWait() noexcept = default;

AbilityEffectRemoval AbilityEffectRemovedWait::Removal() const noexcept {
    const AbilityEffectRemoval* const last = results_.Last();
    return last != nullptr ? *last : AbilityEffectRemoval::None;
}

// --- AbilityUseWait ---

AbilityUseWait::AbilityUseWait(Allocator& allocator) noexcept
    : AbilityWait(allocator), results_(allocator) {
}

AbilityUseWait::~AbilityUseWait() noexcept = default;

AbilityUse AbilityUseWait::Use() const noexcept {
    const AbilityUse* const last = results_.Last();
    return last != nullptr ? detail::AbilityScriptNotices::Copy(*UsedWorld(), *last)
                           : AbilityUse(results_.GetAllocator());
}

Array<AbilityUse> AbilityUseWait::TakeUses() noexcept {
    return results_.Take();
}

// --- AbilityInputWait ---

AbilityInputWait::AbilityInputWait(Allocator& allocator) noexcept
    : AbilityWait(allocator), results_(allocator) {
}

AbilityInputWait::~AbilityInputWait() noexcept = default;

double AbilityInputWait::Seconds() const noexcept {
    const double* const last = results_.Last();
    return last != nullptr ? *last : 0.0;
}

// --- AbilityConfirmWait ---

AbilityConfirmWait::AbilityConfirmWait(Allocator& allocator) noexcept
    : AbilityWait(allocator), results_(allocator) {
}

AbilityConfirmWait::~AbilityConfirmWait() noexcept = default;

ConfirmAnswer AbilityConfirmWait::Answer() const noexcept {
    const ConfirmAnswer* const last = results_.Last();
    return last != nullptr ? *last : ConfirmAnswer::Cancelled;
}

// --- AbilityStateWait ---

AbilityStateWait::AbilityStateWait(Allocator& allocator) noexcept
    : AbilityWait(allocator), results_(allocator) {
}

AbilityStateWait::~AbilityStateWait() noexcept = default;

AbilityStateEnd AbilityStateWait::Reason() const noexcept {
    const AbilityStateEnd* const last = results_.Last();
    return last != nullptr ? *last : AbilityStateEnd::Interrupted;
}

// --- AbilityTouchWait ---

AbilityTouchWait::AbilityTouchWait(Allocator& allocator) noexcept
    : AbilityWait(allocator), results_(allocator) {
}

AbilityTouchWait::~AbilityTouchWait() noexcept = default;

Optional<TraceHit> AbilityTouchWait::Hit() const noexcept {
    const TraceHit* const last = results_.Last();
    return last != nullptr ? Optional<TraceHit>(*last) : Optional<TraceHit>();
}

Array<TraceHit> AbilityTouchWait::TakeHits() noexcept {
    return results_.Take();
}

// --- AbilityMovementWait ---

AbilityMovementWait::AbilityMovementWait(Allocator& allocator) noexcept
    : AbilityWait(allocator), results_(allocator) {
}

AbilityMovementWait::~AbilityMovementWait() noexcept = default;

MovementModeChange AbilityMovementWait::Change() const noexcept {
    const MovementModeChange* const last = results_.Last();
    return last != nullptr ? *last : MovementModeChange{};
}

Array<MovementModeChange> AbilityMovementWait::TakeChanges() noexcept {
    return results_.Take();
}

// --- AbilityMoveWait ---

AbilityMoveWait::AbilityMoveWait(Allocator& allocator) noexcept
    : AbilityWait(allocator), results_(allocator) {
}

AbilityMoveWait::~AbilityMoveWait() noexcept = default;

bool AbilityMoveWait::HasArrived() const noexcept {
    const bool* const last = results_.Last();
    return last != nullptr && *last;
}

// --- AbilityTargetsWait ---

AbilityTargetsWait::AbilityTargetsWait(Allocator& allocator) noexcept
    : AbilityWait(allocator), results_(allocator) {
}

AbilityTargetsWait::~AbilityTargetsWait() noexcept = default;

Result<WeakObjectRef<AbilityTargets>>
AbilityTargetsWait::MakeTargets(const detail::AbilityTargetsHeard& heard) const noexcept {
    using Made = Result<WeakObjectRef<AbilityTargets>>;
    if (!heard.targets.HasValue()) {
        return Made::Success({});
    }

    auto copy = heard.targets.Value().TryClone();
    return copy ? Values::Make(*UsedWorld(), Move(copy.Value()), ResultOwner())
                : Made::Failure(copy.Error());
}

TargetAnswer AbilityTargetsWait::Answer() const noexcept {
    const detail::AbilityTargetsHeard* const last = results_.Last();
    return last != nullptr ? last->answer : TargetAnswer::Cancelled;
}

WeakObjectRef<AbilityTargets> AbilityTargetsWait::Targets() const noexcept {
    const detail::AbilityTargetsHeard* const last = results_.Last();
    return last != nullptr ? WaitCall("AbilityTargetsWait", "Targets").Object(MakeTargets(*last))
                           : WeakObjectRef<AbilityTargets>();
}

Array<AbilityTargetChoice> AbilityTargetsWait::TakeTargets() noexcept {
    Array<AbilityTargetChoice> made(results_.GetAllocator());
    const Array<detail::AbilityTargetsHeard> taken = results_.Take();
    auto copied = made.TryReserve(taken.Size());
    for (usize index = 0; copied && index < taken.Size(); ++index) {
        const auto targets = MakeTargets(taken[index]);
        copied = targets ? made.TryPushBack({taken[index].answer, targets.Value()})
                         : Result<void>::Failure(targets.Error());
    }

    // 만들지 못한 뒤의 것은 버린다.
    (void)WaitCall("AbilityTargetsWait", "TakeTargets").Check(copied);
    return made;
}

WeakObjectRef<AbilityTargetActor> AbilityTargetsWait::TargetActor() const noexcept {
    const SharedPtr<GameplayTask> task = RunningTask();
    // 이 기다리기는 WaitTargetsTask로만 시작한다.
    return WeakObjectRef<AbilityTargetActor>(
        task ? static_cast<const WaitTargetsTask&>(*task).TargetActor() : ObjectHandle{});
}

} // namespace rocks
