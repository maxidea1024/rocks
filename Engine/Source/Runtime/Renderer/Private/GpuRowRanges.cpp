#include <Renderer/GpuRowRanges.h>

namespace rocks::render {

GpuRowRanges::GpuRowRanges(Allocator& allocator, uint32 capacity, uint32 frameSlots) noexcept
    : ranges_(allocator, capacity), released_(allocator), returning_(allocator),
      frameSlots_(frameSlots) {
}

Result<void> GpuRowRanges::Reserve(usize takes, usize releases) noexcept {
    if (auto reserved = ranges_.Reserve(takes, released_.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = returning_.TryEnsureCapacity(released_.Size()); !reserved) {
        return reserved;
    }

    return released_.TryEnsureCapacity(released_.Size() + releases);
}

uint32 GpuRowRanges::Take(uint32 count) noexcept {
    const auto first = ranges_.Allocate(count);
    if (!first) {
        return None;
    }

    const uint32 end = first.Value() + count;
    highWater_ = end > highWater_ ? end : highWater_;
    return first.Value();
}

void GpuRowRanges::Release(const ElementRange& range, uint64 frame) noexcept {
    held_ += range.count;
    // 자리는 Reserve가 잡았다.
    (void)released_.TryPushBack(ReleasedRange{range, frame});
}

void GpuRowRanges::ReturnReleased(uint64 frame) noexcept {
    // 놓은 프레임 + slot 수 ≤ 이번 프레임이면 그 프레임까지의 GPU 일은 끝났다(22.7절 귀납).
    usize count = 0;
    returning_.Clear();
    while (count < released_.Size() && released_[count].frame + frameSlots_ <= frame) {
        held_ -= released_[count].range.count;
        (void)returning_.TryPushBack(released_[count].range);
        ++count;
    }

    if (count == 0) {
        return;
    }

    returning_.Sort([](const ElementRange& left, const ElementRange& right) noexcept {
        return left.first > right.first;
    });
    ranges_.FreeSorted(returning_.View());
    // 돌려준 앞부분을 지운다(누적한 수만큼 자라지 않는다).
    for (usize index = count; index < released_.Size(); ++index) {
        released_[index - count] = released_[index];
    }

    (void)released_.TryResize(released_.Size() - count);
}

} // namespace rocks::render
