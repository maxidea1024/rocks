#include "AnimationBudgetGroups.h"

#include <Core/Assert.h>
#include <Platform/PlatformMath.h>

namespace rocks {

namespace {

constexpr uint32 BudgetOffsetsPerWord = 64;

} // namespace

Result<uint32> AnimationBudgetGroups::Add(ObjectHandle component) noexcept {
    if (firstFree_ != AnimationBudgetSlot::None) {
        const uint32 slot = firstFree_;
        firstFree_ = slots_[slot].nextFree;
        slots_[slot] = {};
        slots_[slot].component = component;
        return Result<uint32>::Success(slot);
    }

    // 묶음은 컴포넌트보다 많을 수 없다. 자리를 만들기 전에 나머지의 용량을 먼저 잡는다.
    const usize count = slots_.Size() + 1;
    if (auto reserved = entries_.TryEnsureCapacity(count); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto reserved = roots_.TryEnsureCapacity(count); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    const usize words = (count + BudgetOffsetsPerWord - 1) / BudgetOffsetsPerWord;
    if (usedOffsets_.Size() < words) {
        if (auto pushed = usedOffsets_.TryPushBack(0); !pushed) {
            return Result<uint32>::Failure(pushed.Error());
        }
    }

    AnimationBudgetSlot added;
    added.component = component;
    if (auto pushed = slots_.TryPushBack(added); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(count - 1));
}

void AnimationBudgetGroups::Remove(uint32 slot) noexcept {
    ROCKS_ASSERT(IsUsed(slot));
    RemoveEntry(slot);
    slots_[slot] = {};
    slots_[slot].nextFree = firstFree_;
    firstFree_ = slot;
}

void AnimationBudgetGroups::BeginGather() noexcept {
    for (AnimationBudgetEntry& entry : entries_) {
        entry.BeginGather();
    }
}

void AnimationBudgetGroups::Join(uint32 slot, uint32 root) noexcept {
    slots_[slot].root = root;
    if (root != slot) {
        RemoveEntry(slot);
    } else if (slots_[slot].entry == AnimationBudgetSlot::None) {
        AddEntry(slot);
    }
}

void AnimationBudgetGroups::GatherMembers() noexcept {
    for (const AnimationBudgetSlot& slot : slots_) {
        if (slot.root == AnimationBudgetSlot::None) {
            continue;
        }

        const uint32 entry = slots_[slot.root].entry;
        if (entry != AnimationBudgetSlot::None) {
            entries_[entry].Gather(slot.member);
        }
    }

    for (usize index = 0; index < entries_.Size(); ++index) {
        if (!slots_[roots_[index]].canTick) {
            entries_[index].presence = AnimationBudgetPresence::Absent;
        }
    }
}

const AnimationBudgetEntry* AnimationBudgetGroups::EntryOf(uint32 slot) const noexcept {
    const uint32 root = slots_[slot].root;
    if (root == AnimationBudgetSlot::None || slots_[root].entry == AnimationBudgetSlot::None) {
        return nullptr;
    }

    return &entries_[slots_[root].entry];
}

void AnimationBudgetGroups::ClearEntries() noexcept {
    for (AnimationBudgetSlot& slot : slots_) {
        slot.root = AnimationBudgetSlot::None;
        slot.entry = AnimationBudgetSlot::None;
    }

    entries_.Clear();
    roots_.Clear();
    for (uint64& word : usedOffsets_) {
        word = 0;
    }
}

void AnimationBudgetGroups::AddEntry(uint32 slot) noexcept {
    AnimationBudgetEntry entry;
    entry.BeginGather();
    entry.frameOffset = TakeOffset();
    slots_[slot].entry = static_cast<uint32>(entries_.Size());
    // Add가 자리의 수만큼 용량을 잡았다.
    (void)entries_.TryPushBack(entry);
    (void)roots_.TryPushBack(slot);
}

void AnimationBudgetGroups::RemoveEntry(uint32 slot) noexcept {
    const uint32 index = slots_[slot].entry;
    if (index == AnimationBudgetSlot::None) {
        return;
    }

    const uint32 offset = entries_[index].frameOffset;
    usedOffsets_[offset / BudgetOffsetsPerWord] &= ~(uint64{1} << (offset % BudgetOffsetsPerWord));

    // 마지막 묶음을 빈 곳으로 옮긴다. 배분의 차례는 번호가 정하므로 자리는 뜻이 없다.
    slots_[roots_.Last()].entry = index;
    slots_[slot].entry = AnimationBudgetSlot::None;
    (void)entries_.TryRemoveAtSwap(index);
    (void)roots_.TryRemoveAtSwap(index);
}

uint32 AnimationBudgetGroups::TakeOffset() noexcept {
    for (usize index = 0; index < usedOffsets_.Size(); ++index) {
        const uint64 unused = ~usedOffsets_[index];
        if (unused != 0) {
            const uint32 bit = platform::PlatformMath::CountTrailingZeros64(unused);
            usedOffsets_[index] |= uint64{1} << bit;
            return static_cast<uint32>(index) * BudgetOffsetsPerWord + bit;
        }
    }

    // 번호는 자리의 수만큼 있고 묶음은 그보다 많을 수 없다.
    ROCKS_ASSERT(false);
    return 0;
}

} // namespace rocks
