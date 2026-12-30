#include "SmartObjectWorldState.h"
#include "SmartObjectsLog.h"

#include <Core/Move.h>
#include <SmartObjects/SmartObjectSubsystem.h>

// Smart Object의 예약·점유·해제·중단이다(Docs/Design/SmartObject 4.4·4.5절).
namespace rocks {

Result<bool> SmartObjectSubsystem::CheckClaim(SmartObjectSlotHandle slot,
                                              SmartObjectClaimPriority priority) const noexcept {
    const SmartObjectSlotRuntime* const found = FindLiveSlot(slot);
    if (found == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    if (!found->enabled || !FindLive(slot.object)->IsEnabled()) {
        return Result<bool>::Failure(ErrorCode::NotReady);
    }

    if (!found->CanTake(priority)) {
        return Result<bool>::Failure(ErrorCode::Busy);
    }

    return Result<bool>::Success(found->state != SmartObjectSlotState::Free);
}

bool SmartObjectSubsystem::CanClaim(SmartObjectSlotHandle slot,
                                    SmartObjectClaimPriority priority) const noexcept {
    return CheckClaim(slot, priority).IsOk();
}

Result<SmartObjectClaimHandle>
SmartObjectSubsystem::ClaimSlot(SmartObjectSlotHandle slot, SmartObjectClaimPriority priority,
                                InstancedStruct<> userData) noexcept {
    using Output = Result<SmartObjectClaimHandle>;
    if (auto running = CheckRunning("ClaimSlot"); !running) {
        return Output::Failure(running.Error());
    }

    const auto takes = CheckClaim(slot, priority);
    if (!takes) {
        return Output::Failure(takes.Error());
    }

    // 앞 예약을 끊기 전에 할당한다.
    auto shared = SharedPtr<InstancedStruct<>>::TryMake(allocator_, Move(userData));
    if (!shared) {
        return Output::Failure(shared.Error());
    }

    const SharedPtr<const InstancedStruct<>> user = Move(shared.Value());
    if (takes.Value()) {
        Interrupt(slot, FindLiveSlot(slot)->user);
        // 알림을 받은 쪽이 객체를 없앴거나 자리를 끄거나 먼저 예약했을 수 있다.
        const auto free = CheckClaim(slot, priority);
        if (!free) {
            return Output::Failure(free.Error());
        }

        if (free.Value()) {
            return Output::Failure(ErrorCode::Busy);
        }
    }

    if (++state_->lastUser == 0) {
        ++state_->lastUser;
    }

    SmartObjectClaimHandle claim;
    claim.slot = slot;
    claim.user.value = state_->lastUser;
    SmartObjectSlotRuntime& claimed = *FindLiveSlot(slot);
    claimed.state = SmartObjectSlotState::Claimed;
    claimed.user = claim.user;
    claimed.priority = priority;
    claimed.userData = user;
    SendSlot(slot, SmartObjectChangeReason::SlotClaimed, user.Get());
    return IsClaimValid(claim) ? Output::Success(claim) : Output::Failure(ErrorCode::StaleHandle);
}

Result<SmartObjectSlotRuntime*>
SmartObjectSubsystem::FindClaimed(const SmartObjectClaimHandle& claim) const noexcept {
    using Output = Result<SmartObjectSlotRuntime*>;
    SmartObjectSlotRuntime* const found = FindAnySlot(claim.slot);
    if (found == nullptr) {
        return Output::Failure(ErrorCode::StaleHandle);
    }

    if (!claim.user.IsSet() || found->user != claim.user) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    return Output::Success(found);
}

bool SmartObjectSubsystem::IsClaimValid(const SmartObjectClaimHandle& claim) const noexcept {
    return FindClaimed(claim).IsOk();
}

Result<SmartObjectOccupancy> SmartObjectSubsystem::OccupySlot(const SmartObjectClaimHandle& claim,
                                                              TypeId behaviorClass) noexcept {
    using Output = Result<SmartObjectOccupancy>;
    if (auto running = CheckRunning("OccupySlot"); !running) {
        return Output::Failure(running.Error());
    }

    const SmartObjectRuntime* const object = FindLive(claim.slot.object);
    if (object == nullptr) {
        return Output::Failure(ErrorCode::StaleHandle);
    }

    const auto found = FindClaimed(claim);
    if (!found) {
        return Output::Failure(found.Error());
    }

    if (found.Value()->state != SmartObjectSlotState::Claimed) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    // 레벨이 언로드된 모음의 객체에는 상호작용할 Actor가 없다(7.4절).
    const bool isUnloaded = !object->collection.IsNull() && object->component.IsNull();
    if (!object->IsEnabled() || isUnloaded) {
        return Output::Failure(ErrorCode::NotReady);
    }

    SmartObjectOccupancy occupancy;
    occupancy.definition = object->definition;
    occupancy.behavior = object->definition->FindBehavior(claim.slot.slot, behaviorClass);
    if (occupancy.behavior == nullptr) {
        return Output::Failure(ErrorCode::NotFound);
    }

    found.Value()->state = SmartObjectSlotState::Occupied;
    const SharedPtr<const InstancedStruct<>> user = found.Value()->userData;
    SendSlot(claim.slot, SmartObjectChangeReason::SlotOccupied, user.Get());
    if (!IsClaimValid(claim)) {
        return Output::Failure(ErrorCode::StaleHandle);
    }

    return Output::Success(Move(occupancy));
}

Result<void> SmartObjectSubsystem::ReleaseSlot(const SmartObjectClaimHandle& claim) noexcept {
    if (auto writable = CheckWritable("ReleaseSlot"); !writable) {
        return writable;
    }

    const auto found = FindClaimed(claim);
    if (!found) {
        const SmartObjectSlotRuntime* const slot = FindAnySlot(claim.slot);
        if (slot != nullptr && slot->user.IsSet()) {
            Log::Error(LogSmartObjects,
                       "User {User} can't release slot {Slot} of smart object {Definition}: user "
                       "{Current} has it",
                       claim.user.value, claim.slot.slot,
                       FindAny(claim.slot.object)->definition->Name(), slot->user.value);
        }

        return Result<void>::Failure(found.Error());
    }

    FreeSlot(claim.slot);
    return Result<void>::Success();
}

void SmartObjectSubsystem::FreeSlot(SmartObjectSlotHandle slot) noexcept {
    SmartObjectSlotRuntime& freed = *FindAnySlot(slot);
    // 콜백과 값의 소멸자가 이 subsystem을 다시 불러도 되게, 옮겨 두고 event 뒤에 없앤다.
    const InvalidatedDelegate invalidated = Move(freed.invalidated);
    const Array<InstancedStruct<>> data = Move(freed.data);
    const SharedPtr<const InstancedStruct<>> user = Move(freed.userData);
    freed.state = SmartObjectSlotState::Free;
    freed.user = SmartObjectUserHandle{};
    freed.priority = SmartObjectClaimPriority::None;
    SendSlot(slot, SmartObjectChangeReason::SlotReleased, user.Get());
}

void SmartObjectSubsystem::Interrupt(SmartObjectSlotHandle slot,
                                     SmartObjectUserHandle user) noexcept {
    SmartObjectSlotRuntime* found = FindAnySlot(slot);
    if (found == nullptr || found->user != user) {
        return;
    }

    SmartObjectClaimHandle claim;
    claim.slot = slot;
    claim.user = user;
    // 실행하는 동안 자리가 비워지거나 저장소가 옮겨져도 된다.
    InvalidatedDelegate invalidated = Move(found->invalidated);
    (void)invalidated.ExecuteIfBound(claim, found->state);
    found = FindAnySlot(slot);
    if (found != nullptr && found->user == user) {
        FreeSlot(slot);
    }
}

Result<void> SmartObjectSubsystem::SetSlotInvalidated(const SmartObjectClaimHandle& claim,
                                                      InvalidatedDelegate invalidated) noexcept {
    if (auto writable = CheckWritable("SetSlotInvalidated"); !writable) {
        return writable;
    }

    const auto found = FindClaimed(claim);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    // 앞 구독이 붙든 값은 새 구독을 둔 뒤에 없앤다.
    const InvalidatedDelegate previous = Move(found.Value()->invalidated);
    found.Value()->invalidated = Move(invalidated);
    return Result<void>::Success();
}

Result<void>
SmartObjectSubsystem::ClearSlotInvalidated(const SmartObjectClaimHandle& claim) noexcept {
    return SetSlotInvalidated(claim, InvalidatedDelegate{});
}

Result<void> SmartObjectSubsystem::SetSlotData(const SmartObjectClaimHandle& claim,
                                               InstancedStruct<> data) noexcept {
    if (auto writable = CheckWritable("SetSlotData"); !writable) {
        return writable;
    }

    const auto found = FindClaimed(claim);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (data.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<InstancedStruct<>>& items = found.Value()->data;
    for (InstancedStruct<>& item : items) {
        if (item.Type().Id() == data.Type().Id()) {
            const InstancedStruct<> previous = Move(item);
            item = Move(data);
            return Result<void>::Success();
        }
    }

    return items.TryPushBack(Move(data));
}

Result<SmartObjectSlotState>
SmartObjectSubsystem::SlotState(SmartObjectSlotHandle slot) const noexcept {
    const SmartObjectSlotRuntime* const found = FindAnySlot(slot);
    return found != nullptr ? Result<SmartObjectSlotState>::Success(found->state)
                            : Result<SmartObjectSlotState>::Failure(ErrorCode::StaleHandle);
}

Result<SmartObjectSubsystem::DataView>
SmartObjectSubsystem::SlotData(SmartObjectSlotHandle slot) const noexcept {
    const SmartObjectSlotRuntime* const found = FindAnySlot(slot);
    return found != nullptr ? Result<DataView>::Success(found->data.View())
                            : Result<DataView>::Failure(ErrorCode::StaleHandle);
}

Result<SmartObjectSubsystem::DataView>
SmartObjectSubsystem::SlotUser(SmartObjectSlotHandle slot) const noexcept {
    const SmartObjectSlotRuntime* const found = FindAnySlot(slot);
    if (found == nullptr) {
        return Result<DataView>::Failure(ErrorCode::StaleHandle);
    }

    return Result<DataView>::Success(found->userData ? DataView(found->userData.Get(), 1)
                                                     : DataView{});
}

} // namespace rocks
