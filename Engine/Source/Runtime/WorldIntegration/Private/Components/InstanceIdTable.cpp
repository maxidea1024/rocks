#include <Base/NumericLimits.h>
#include <Core/Assert.h>
#include <WorldIntegration/Components/InstanceIdTable.h>

namespace rocks {

namespace {

constexpr uint32 LastInstanceGeneration = NumericLimits<uint32>::Max();

// 확보한 용량 안의 변경은 실패하지 않는다.
void RequireIdCapacity(const Result<void>& result) noexcept {
    ROCKS_ASSERT(result.IsOk());
}

} // namespace

InstanceIdTable::InstanceIdTable(Allocator& allocator, uint32 firstGeneration) noexcept
    : baseGeneration_(firstGeneration == 0 ? 1 : firstGeneration), lastGeneration_(baseGeneration_),
      slotOfIndex_(allocator), indexOfSlot_(allocator), generationOfSlot_(allocator),
      freeSlots_(allocator) {
}

uint32 InstanceIdTable::SlotCount() const noexcept {
    return hasArrays_ ? static_cast<uint32>(indexOfSlot_.Size()) : static_cast<uint32>(count_);
}

Result<void> InstanceIdTable::TryReserveAdd(int32 count) noexcept {
    ROCKS_ASSERT(count >= 0);
    if (!hasArrays_) {
        return Result<void>::Success();
    }

    const usize added = static_cast<usize>(count);
    const usize reused = added < freeSlots_.Size() ? added : freeSlots_.Size();
    const usize slots = indexOfSlot_.Size() + (added - reused);
    if (auto reserved = slotOfIndex_.TryEnsureCapacity(slotOfIndex_.Size() + added); !reserved) {
        return reserved;
    }

    if (auto reserved = indexOfSlot_.TryEnsureCapacity(slots); !reserved) {
        return reserved;
    }

    if (auto reserved = generationOfSlot_.TryEnsureCapacity(slots); !reserved) {
        return reserved;
    }

    return freeSlots_.TryEnsureCapacity(slots);
}

PrimitiveInstanceId InstanceIdTable::Add() noexcept {
    const int32 index = count_;
    ++count_;
    if (!hasArrays_) {
        return PrimitiveInstanceId{static_cast<uint32>(index), baseGeneration_};
    }

    uint32 slot = 0;
    if (!freeSlots_.IsEmpty()) {
        slot = freeSlots_.Last();
        RequireIdCapacity(freeSlots_.TryResize(freeSlots_.Size() - 1));
        indexOfSlot_[slot] = index;
    } else {
        slot = static_cast<uint32>(indexOfSlot_.Size());
        RequireIdCapacity(indexOfSlot_.TryPushBack(index));
        RequireIdCapacity(generationOfSlot_.TryPushBack(baseGeneration_));
    }

    RequireIdCapacity(slotOfIndex_.TryPushBack(slot));
    return PrimitiveInstanceId{slot, generationOfSlot_[slot]};
}

Result<void> InstanceIdTable::TryPrepareRemove() noexcept {
    if (hasArrays_) {
        return Result<void>::Success();
    }

    const usize count = static_cast<usize>(count_);
    if (auto reserved = slotOfIndex_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    if (auto reserved = indexOfSlot_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    if (auto reserved = generationOfSlot_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    if (auto reserved = freeSlots_.TryEnsureCapacity(count); !reserved) {
        return reserved;
    }

    for (int32 index = 0; index < count_; ++index) {
        RequireIdCapacity(slotOfIndex_.TryPushBack(static_cast<uint32>(index)));
        RequireIdCapacity(indexOfSlot_.TryPushBack(index));
        RequireIdCapacity(generationOfSlot_.TryPushBack(baseGeneration_));
    }

    hasArrays_ = true;
    return Result<void>::Success();
}

void InstanceIdTable::FreeSlot(uint32 slot) noexcept {
    indexOfSlot_[slot] = InvalidIndex;
    uint32& generation = generationOfSlot_[slot];
    if (generation == LastInstanceGeneration) {
        return;
    }

    ++generation;
    lastGeneration_ = generation > lastGeneration_ ? generation : lastGeneration_;
    RequireIdCapacity(freeSlots_.TryPushBack(slot));
}

PrimitiveInstanceId InstanceIdTable::RemoveAt(int32 index) noexcept {
    ROCKS_ASSERT(hasArrays_ && index >= 0 && index < count_);
    const PrimitiveInstanceId removed = IdAt(index);
    RequireIdCapacity(slotOfIndex_.TryRemoveAt(static_cast<usize>(index)));
    --count_;
    for (int32 moved = index; moved < count_; ++moved) {
        indexOfSlot_[slotOfIndex_[static_cast<usize>(moved)]] = moved;
    }

    FreeSlot(removed.slot);
    return removed;
}

PrimitiveInstanceId InstanceIdTable::RemoveAtSwap(int32 index) noexcept {
    ROCKS_ASSERT(hasArrays_ && index >= 0 && index < count_);
    const PrimitiveInstanceId removed = IdAt(index);
    RequireIdCapacity(slotOfIndex_.TryRemoveAtSwap(static_cast<usize>(index)));
    --count_;
    if (index < count_) {
        indexOfSlot_[slotOfIndex_[static_cast<usize>(index)]] = index;
    }

    FreeSlot(removed.slot);
    return removed;
}

void InstanceIdTable::Reset(int32 count) noexcept {
    ROCKS_ASSERT(count >= 0);
    // 준 id가 없으면 무효로 만들 것도 없다.
    if (SlotCount() > 0) {
        // 끝에 닿으면 1부터 다시 센다. 그때는 세대 1이던 옛 id가 다시 유효해질 수 있다: slot
        // 하나를 2^32번 비우거나 전체를 2^32번 다시 만든 뒤에만 생긴다.
        lastGeneration_ = lastGeneration_ == LastInstanceGeneration ? 1 : lastGeneration_ + 1;
        baseGeneration_ = lastGeneration_;
    }

    slotOfIndex_.Clear();
    indexOfSlot_.Clear();
    generationOfSlot_.Clear();
    freeSlots_.Clear();
    hasArrays_ = false;
    count_ = count;
}

uint32 InstanceIdTable::GenerationOf(uint32 slot) const noexcept {
    return hasArrays_ ? generationOfSlot_[slot] : baseGeneration_;
}

PrimitiveInstanceId InstanceIdTable::IdAt(int32 index) const noexcept {
    ROCKS_ASSERT(index >= 0 && index < count_);
    const uint32 slot =
        hasArrays_ ? slotOfIndex_[static_cast<usize>(index)] : static_cast<uint32>(index);
    return PrimitiveInstanceId{slot, GenerationOf(slot)};
}

int32 InstanceIdTable::IndexOfSlot(uint32 slot) const noexcept {
    if (slot >= SlotCount()) {
        return InvalidIndex;
    }

    return hasArrays_ ? indexOfSlot_[slot] : static_cast<int32>(slot);
}

int32 InstanceIdTable::Find(PrimitiveInstanceId id) const noexcept {
    if (id.IsNull() || id.slot >= SlotCount() || GenerationOf(id.slot) != id.generation) {
        return InvalidIndex;
    }

    return IndexOfSlot(id.slot);
}

} // namespace rocks
