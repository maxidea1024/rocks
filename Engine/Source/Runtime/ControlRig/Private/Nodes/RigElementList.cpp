#include "RigElementList.h"

#include <ControlRig/RigElementRef.h>

namespace rocks::rig_nodes {

RigElementFilter ReadFilter(const RigValueView& value) noexcept {
    const int32 number = value.Get<int32>();
    return number >= 0 && number <= static_cast<int32>(RigElementFilter::Socket)
               ? static_cast<RigElementFilter>(number)
               : RigElementFilter::All;
}

bool PassesFilter(RigElementKind kind, RigElementFilter filter) noexcept {
    switch (filter) {
    case RigElementFilter::All:
        return true;
    case RigElementFilter::Bone:
        return kind == RigElementKind::Bone;
    case RigElementFilter::Pivot:
        return kind == RigElementKind::Pivot;
    case RigElementFilter::Control:
        return kind == RigElementKind::Control;
    case RigElementFilter::Curve:
        return kind == RigElementKind::Curve;
    case RigElementFilter::Socket:
        return kind == RigElementKind::Socket;
    }

    return false;
}

void RigElementList::AddFollowers(uint32 element, bool isRecursive) noexcept {
    if (!memory_.IsEmpty()) {
        count_ += context_.Hierarchy().CollectFollowers(
            element, isRecursive, memory_.Slice(count_, memory_.Size() - count_));
    }
}

void RigElementList::Reverse() noexcept {
    for (uint32 front = 0; front < count_ / 2; ++front) {
        const uint32 back = count_ - 1 - front;
        const uint32 moved = memory_[front];
        memory_[front] = memory_[back];
        memory_[back] = moved;
    }
}

void RigElementList::Remove(uint32 element) noexcept {
    uint32 kept = 0;
    for (uint32 index = 0; index < count_; ++index) {
        if (memory_[index] != element) {
            memory_[kept++] = memory_[index];
        }
    }

    count_ = kept;
}

void RigElementList::WriteTo(const RigValueSlot& items, RigElementFilter filter) const noexcept {
    const RigHierarchy& hierarchy = context_.Hierarchy();
    uint32 passed = 0;
    for (uint32 index = 0; index < count_; ++index) {
        passed += PassesFilter(hierarchy.Kind(memory_[index]), filter) ? 1 : 0;
    }

    if (!context_.Resize(items, passed)) {
        return;
    }

    const Span<RigElementRef> results = items.Values<RigElementRef>();
    uint32 next = 0;
    for (uint32 index = 0; index < count_; ++index) {
        const uint32 element = memory_[index];
        if (PassesFilter(hierarchy.Kind(element), filter)) {
            results[next++] = RigElementRef{hierarchy.Key(element), element};
        }
    }
}

} // namespace rocks::rig_nodes
