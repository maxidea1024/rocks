#include "BakeLightmapQueue.h"

#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

ErrorCode BakeLightmapQueue::Fill(Span<const BakeWorkUnit> units, Span<const uint32> pending,
                                  usize allocationCount) noexcept {
    if (!units_.TryAppend(pending) || !ranges_.TryResize(allocationCount)) {
        return ErrorCode::OutOfMemory;
    }

    // 라이트맵 단위는 할당 순서라 한 할당의 것이 이어져 있다.
    for (usize index = 0; index < units_.Size(); ++index) {
        Range& range = ranges_[units[units_[index]].allocation];
        range.next = range.end == 0 ? index : range.next;
        range.end = index + 1;
    }

    left_ = units_.Size();
    return ErrorCode::None;
}

ErrorCode BakeLightmapQueue::Take(Span<const uint32> priority, usize count,
                                  Array<uint32>& out) noexcept {
    out.Clear();
    if (!out.TryReserve(math::Min(count, left_))) {
        return ErrorCode::OutOfMemory;
    }

    // 겹친 번호는 두 번째에 남은 것이 없다.
    for (const uint32 allocation : priority) {
        if (allocation < ranges_.Size()) {
            TakeFrom(allocation, count, out);
        }
    }

    while (out.Size() < count && left_ > 0) {
        TakeFrom(firstAllocation_, count, out);
        firstAllocation_ += Has(firstAllocation_) ? 0 : 1;
    }

    return ErrorCode::None;
}

void BakeLightmapQueue::TakeFrom(uint32 allocation, usize count, Array<uint32>& out) noexcept {
    Range& range = ranges_[allocation];
    while (range.next < range.end && out.Size() < count) {
        (void)out.TryPushBack(uint32{units_[range.next]});
        ++range.next;
        --left_;
    }
}

} // namespace rocks::ignis
