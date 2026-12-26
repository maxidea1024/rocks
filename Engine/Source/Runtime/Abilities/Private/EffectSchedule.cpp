#include "EffectSchedule.h"

#include "AbilitySystemState.h"

#include <Core/Assert.h>
#include <Core/Move.h>
#include <GameplayTasks/GameplayTask.h>

namespace rocks::detail {

Result<uint32> EffectSchedule::Create(EffectScheduleKind kind,
                                      const SharedPtr<AbilitySystemState>& owner,
                                      uint64 serial) noexcept {
    Slot slot;
    slot.item.kind = kind;
    slot.item.owner = WeakPtr<AbilitySystemState>(owner);
    slot.item.serial = serial;
    return AddSlot(Move(slot));
}

Result<uint32> EffectSchedule::CreateTimer(const SharedPtr<GameplayTask>& task) noexcept {
    Slot slot;
    slot.item.kind = EffectScheduleKind::Timer;
    slot.item.task = WeakPtr<GameplayTask>(task);
    return AddSlot(Move(slot));
}

Result<uint32> EffectSchedule::AddSlot(Slot&& slot) noexcept {
    using Created = Result<uint32>;
    if (!free_.IsEmpty()) {
        const uint32 reused = free_.Last();
        (void)free_.TryPopBack();
        slots_[reused] = Move(slot);
        return Created::Success(reused);
    }

    if (slots_.Size() >= NotQueued) {
        return Created::Failure(ErrorCode::CapacityExceeded);
    }

    // Start와 Destroy가 실패하지 않게 셋을 함께 늘린다.
    const usize count = slots_.Size() + 1;
    if (auto reserved = slots_.TryReserve(count); !reserved) {
        return Created::Failure(reserved.Error());
    }

    if (auto reserved = free_.TryReserve(count); !reserved) {
        return Created::Failure(reserved.Error());
    }

    if (auto reserved = heap_.TryReserve(count); !reserved) {
        return Created::Failure(reserved.Error());
    }

    (void)slots_.TryPushBack(Move(slot));
    return Created::Success(static_cast<uint32>(count - 1));
}

void EffectSchedule::Destroy(uint32 slot) noexcept {
    if (slot == NoSlot) {
        return;
    }

    Stop(slot);
    slots_[slot].item.owner.Reset();
    slots_[slot].item.task.Reset();
    (void)free_.TryPushBack(slot);
}

bool EffectSchedule::IsBefore(uint32 left, uint32 right) const noexcept {
    const Slot& a = slots_[left];
    const Slot& b = slots_[right];
    if (a.item.time != b.item.time) {
        return a.item.time < b.item.time;
    }

    return a.item.kind != b.item.kind ? a.item.kind < b.item.kind : a.order < b.order;
}

void EffectSchedule::Place(uint32 slot, uint32 position) noexcept {
    heap_[position] = slot;
    slots_[slot].position = position;
}

void EffectSchedule::MoveUp(uint32 position) noexcept {
    const uint32 slot = heap_[position];
    while (position > 0) {
        const uint32 parent = (position - 1) / 2;
        if (!IsBefore(slot, heap_[parent])) {
            break;
        }

        Place(heap_[parent], position);
        position = parent;
    }

    Place(slot, position);
}

void EffectSchedule::MoveDown(uint32 position) noexcept {
    const uint32 slot = heap_[position];
    const usize count = heap_.Size();
    for (;;) {
        usize child = usize{position} * 2 + 1;
        if (child >= count) {
            break;
        }

        if (child + 1 < count && IsBefore(heap_[child + 1], heap_[child])) {
            ++child;
        }

        if (!IsBefore(heap_[child], slot)) {
            break;
        }

        Place(heap_[child], position);
        position = static_cast<uint32>(child);
    }

    Place(slot, position);
}

void EffectSchedule::Start(uint32 slot, double time) noexcept {
    ROCKS_ASSERT(slot < slots_.Size());
    Slot& entry = slots_[slot];
    entry.item.time = time;
    entry.order = nextOrder_++;
    if (entry.position == NotQueued) {
        const auto position = static_cast<uint32>(heap_.Size());
        (void)heap_.TryPushBack(slot);
        entry.position = position;
    }

    MoveUp(entry.position);
    MoveDown(entry.position);
}

void EffectSchedule::Stop(uint32 slot) noexcept {
    ROCKS_ASSERT(slot < slots_.Size());
    const uint32 position = slots_[slot].position;
    if (position == NotQueued) {
        return;
    }

    slots_[slot].position = NotQueued;
    const uint32 moved = heap_.Last();
    (void)heap_.TryPopBack();
    if (moved != slot) {
        Place(moved, position);
        MoveUp(position);
        MoveDown(slots_[moved].position);
    }
}

double EffectSchedule::TimeOf(uint32 slot) const noexcept {
    ROCKS_ASSERT(slot < slots_.Size() && slots_[slot].position != NotQueued);
    return slots_[slot].item.time;
}

bool EffectSchedule::PopDue(double limit, Item& out) noexcept {
    if (heap_.IsEmpty() || slots_[heap_[0]].item.time > limit) {
        return false;
    }

    const uint32 slot = heap_[0];
    out = slots_[slot].item;
    Stop(slot);
    return true;
}

} // namespace rocks::detail
