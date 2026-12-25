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

    for (usize index = 0; index < free_.Size(); ++index) {
        ElementRange& range = free_[index];
        if (range.count < count) {
            continue;
        }

        const uint32 first = range.first;
        range.first += count;
        range.count -= count;
        if (range.count == 0) {
            (void)free_.TryRemoveAt(index);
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

void ElementRangeAllocator::Free(uint32 first, uint32 count) noexcept {
    allocated_ -= count;
    --live_;
    usize next = 0;
    while (next < free_.Size() && free_[next].first < first) {
        ++next;
    }

    const bool joinsPrevious = next > 0 && free_[next - 1].first + free_[next - 1].count == first;
    const bool joinsNext = next < free_.Size() && first + count == free_[next].first;
    if (joinsPrevious) {
        free_[next - 1].count += count;
        if (joinsNext) {
            free_[next - 1].count += free_[next].count;
            (void)free_.TryRemoveAt(next);
        }
    } else if (joinsNext) {
        free_[next].first = first;
        free_[next].count += count;
    } else {
        // 끝에 두고 자리로 옮긴다(자리는 Allocate가 잡았다).
        (void)free_.TryPushBack(ElementRange{first, count});
        for (usize index = free_.Size() - 1; index > next; --index) {
            free_[index] = free_[index - 1];
        }

        free_[next] = ElementRange{first, count};
    }

    if (const ElementRange last = free_.Last(); last.first + last.count == size_) {
        size_ = last.first;
        (void)free_.TryPopBack();
    }
}

} // namespace rocks::render
