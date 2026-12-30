#include <Renderer/ElementRangeAllocator.h>

namespace rocks::render {

ElementRangeAllocator::ElementRangeAllocator(Allocator& allocator, uint32 capacity) noexcept
    : free_(allocator), capacity_(capacity) {
}

Result<uint32> ElementRangeAllocator::Allocate(uint32 count) noexcept {
    if (count == 0) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    // 빈 구간은 준 구간마다 하나를 넘지 않는다. 놓을 때 할당하지 않도록 자리를 먼저 잡는다.
    if (auto reserved = free_.TryEnsureCapacity(usize{live_} + 1); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    for (usize left = free_.Size(); left > 0; --left) {
        ElementRange& range = free_[left - 1];
        if (range.count < count) {
            continue;
        }

        const uint32 first = range.first;
        range.first += count;
        range.count -= count;
        if (range.count == 0) {
            (void)free_.TryRemoveAt(left - 1);
        }

        allocated_ += count;
        ++live_;
        return Result<uint32>::Success(first);
    }

    if (count > capacity_ - size_) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    const uint32 first = size_;
    size_ += count;
    allocated_ += count;
    ++live_;
    return Result<uint32>::Success(first);
}

bool ElementRangeAllocator::CanAllocate(uint32 count) const noexcept {
    if (count == 0) {
        return false;
    }

    if (count <= capacity_ - size_) {
        return true;
    }

    for (const ElementRange& range : free_) {
        if (range.count >= count) {
            return true;
        }
    }

    return false;
}

Result<void> ElementRangeAllocator::Reserve(usize allocations, usize frees) noexcept {
    const usize forAllocations = usize{live_} + allocations;
    const usize forFrees = free_.Size() + frees;
    return free_.TryEnsureCapacity(forAllocations > forFrees ? forAllocations : forFrees);
}

void ElementRangeAllocator::RaiseCapacity(uint32 capacity) noexcept {
    capacity_ = capacity > capacity_ ? capacity : capacity_;
}

void ElementRangeAllocator::Free(uint32 first, uint32 count) noexcept {
    allocated_ -= count;
    --live_;
    // 놓는 구간보다 낮은 첫 구간의 자리다(내림차순).
    usize lower = 0;
    usize end = free_.Size();
    while (lower < end) {
        const usize middle = lower + (end - lower) / 2;
        if (free_[middle].first > first) {
            lower = middle + 1;
        } else {
            end = middle;
        }
    }

    const bool joinsHigher = lower > 0 && first + count == free_[lower - 1].first;
    const bool joinsLower =
        lower < free_.Size() && free_[lower].first + free_[lower].count == first;
    if (joinsLower) {
        free_[lower].count += count;
        if (joinsHigher) {
            free_[lower].count += free_[lower - 1].count;
            (void)free_.TryRemoveAt(lower - 1);
        }
    } else if (joinsHigher) {
        free_[lower - 1].first = first;
        free_[lower - 1].count += count;
    } else {
        // 끝에 두고 자리로 옮긴다(자리는 Allocate가 잡았다).
        (void)free_.TryPushBack(ElementRange{first, count});
        for (usize index = free_.Size() - 1; index > lower; --index) {
            free_[index] = free_[index - 1];
        }

        free_[lower] = ElementRange{first, count};
    }

    TrimEnd();
}

void ElementRangeAllocator::FreeSorted(Span<const ElementRange> ranges) noexcept {
    if (ranges.IsEmpty()) {
        return;
    }

    for (const ElementRange& range : ranges) {
        allocated_ -= range.count;
    }

    live_ -= static_cast<uint32>(ranges.Size());
    // 두 내림차순 목록을 뒤(낮은 쪽)에서부터 합친다. 놓을 것이 남지 않으면 앞은 그대로다.
    usize from = free_.Size();
    usize freeing = ranges.Size();
    usize to = from + freeing;
    (void)free_.TryResize(to);
    while (freeing > 0) {
        if (from > 0 && free_[from - 1].first < ranges[freeing - 1].first) {
            free_[--to] = free_[--from];
        } else {
            free_[--to] = ranges[--freeing];
        }
    }

    // 합친 부분과 그 바로 앞 구간만 이웃을 합친다.
    usize kept = to > 0 ? to - 1 : 0;
    for (usize index = kept + 1; index < free_.Size(); ++index) {
        const ElementRange range = free_[index];
        if (range.first + range.count == free_[kept].first) {
            free_[kept].first = range.first;
            free_[kept].count += range.count;
        } else {
            free_[++kept] = range;
        }
    }

    (void)free_.TryResize(kept + 1);
    TrimEnd();
}

void ElementRangeAllocator::TrimEnd() noexcept {
    if (free_.IsEmpty()) {
        return;
    }

    if (const ElementRange last = free_[0]; last.first + last.count == size_) {
        size_ = last.first;
        (void)free_.TryRemoveAt(0);
    }
}

} // namespace rocks::render
