#include "SmartObjectEntranceCheck.h"
#include "SmartObjectWorldState.h"

#include <Core/Move.h>
#include <SmartObjects/SmartObjectSubsystem.h>

// 자리의 입구를 찾고 확인하는 함수들이다(Docs/Design/SmartObject 5장).
namespace rocks {

Result<SmartObjectEntranceResult>
SmartObjectSubsystem::FindEntrance(SmartObjectSlotHandle slot,
                                   const SmartObjectEntranceRequest& request) noexcept {
    return FindEntranceOf(slot, nullptr, request);
}

Result<SmartObjectEntranceResult>
SmartObjectSubsystem::UpdateEntrance(const SmartObjectEntranceHandle& entrance,
                                     const SmartObjectEntranceRequest& request) noexcept {
    return FindEntranceOf(entrance.slot, &entrance, request);
}

Result<SmartObjectEntranceResult>
SmartObjectSubsystem::FindEntranceOf(SmartObjectSlotHandle slot,
                                     const SmartObjectEntranceHandle* only,
                                     const SmartObjectEntranceRequest& request) noexcept {
    using Found = Result<SmartObjectEntranceResult>;
    if (FindLiveSlot(slot) == nullptr) {
        return Found::Failure(ErrorCode::StaleHandle);
    }

    // 정의는 이 함수가 끝날 때까지 쥔다.
    const SharedPtr<const SmartObjectTemplate> definition = Definition(slot.object);
    const SmartObjectTemplate::Slot& shape = definition->Slots()[slot.slot];
    if (only != nullptr && !only->IsSlotItself() && only->entrance >= shape.entrances.Size()) {
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    auto place = SlotTransform(slot);
    if (!place) {
        return Found::Failure(place.Error());
    }

    SmartObjectEntranceCheck check(*world_, request, allocator_);
    if (auto ready = check.Prepare(OwnerActor(slot.object)); !ready) {
        return Found::Failure(ready.Error());
    }

    if (auto gathered = check.Gather(shape, place.Value(), slot, only); !gathered) {
        return Found::Failure(gathered.Error());
    }

    SmartObjectEntranceResult result(allocator_);
    for (usize index = 0; index < check.CandidateCount(); ++index) {
        if (auto tested = check.Test(index, result); !tested) {
            return Found::Failure(tested.Error());
        }

        if (result.valid) {
            return Found::Success(Move(result));
        }
    }

    return Found::Failure(ErrorCode::NotFound);
}

Result<void> SmartObjectSubsystem::QueryEntrances(World& world,
                                                  const SmartObjectTemplate& definition,
                                                  const Transform& transform,
                                                  const SmartObjectEntranceRequest& request,
                                                  Array<SmartObjectEntranceResult>& out) noexcept {
    out.Clear();
    if (!transform.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.GetAllocator();
    SmartObjectEntranceCheck check(world, request, allocator);
    if (auto ready = check.Prepare(ObjectHandle{}); !ready) {
        return ready;
    }

    const Span<const SmartObjectTemplate::Slot> slots = definition.Slots();
    for (usize index = 0; index < slots.Size(); ++index) {
        const SmartObjectSlotHandle handle = SlotOf(SmartObjectHandle{}, index);
        Result<void> done =
            check.Gather(slots[index], definition.SlotTransform(index, transform), handle);
        for (usize item = 0; done && item < check.CandidateCount(); ++item) {
            SmartObjectEntranceResult result(allocator);
            done = check.Test(item, result);
            if (done) {
                done = out.TryPushBack(Move(result));
            }
        }

        if (!done) {
            out.Clear();
            return done;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
