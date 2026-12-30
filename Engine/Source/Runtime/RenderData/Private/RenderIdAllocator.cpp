#include <RenderData/RenderIdAllocator.h>

#include <Platform/Fatal.h>

namespace rocks::render {

RenderIdAllocator::RenderIdAllocator(Allocator& allocator, uint32 maxGeneration) noexcept
    : maxGeneration_(maxGeneration), generations_(allocator), alive_(allocator),
      available_(allocator), pending_(allocator) {
    if (maxGeneration == 0) {
        platform::Fatal("RenderIdAllocator maxGeneration must be at least 1");
    }
}

Result<SlotHandle> RenderIdAllocator::Allocate() noexcept {
    if (!available_.IsEmpty()) {
        // 가장 작은 index를 꺼낸다(결정적 — 할당 가능 목록은 내림차순이라 끝이 가장 작다).
        const uint32 index = available_.TryPopBack().Value();
        ++generations_[index];
        alive_[index] = true;
        return Result<SlotHandle>::Success(SlotHandle{index, generations_[index]});
    }

    const uint32 index = static_cast<uint32>(generations_.Size());
    if (index >= RenderIdIndexLimit) {
        return Result<SlotHandle>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = alive_.TryEnsureCapacity(alive_.Size() + 1); !reserved) {
        return Result<SlotHandle>::Failure(reserved.Error());
    }

    if (auto pushed = generations_.TryPushBack(1u); !pushed) {
        return Result<SlotHandle>::Failure(pushed.Error());
    }

    // 용량을 먼저 확보했으므로 실패하지 않는다.
    (void)alive_.TryPushBack(true);
    return Result<SlotHandle>::Success(SlotHandle{index, 1u});
}

Result<void> RenderIdAllocator::Release(SlotHandle handle) noexcept {
    if (!IsAlive(handle)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto pushed = pending_.TryPushBack(handle.index); !pushed) {
        return pushed;
    }

    alive_[handle.index] = false;
    return Result<void>::Success();
}

Result<void> RenderIdAllocator::CommitReleases() noexcept {
    // 용량을 먼저 확보한다(실패하면 아무것도 바꾸지 않는다 — 다시 불러도 이중 삽입이 없다).
    const usize availableCount = available_.Size();
    if (auto reserved = available_.TryEnsureCapacity(availableCount + pending_.Size()); !reserved) {
        return reserved;
    }

    // generation이 다 찬 index는 폐기한다(다시 주지 않는다). 남은 보류를 내림차순으로 정렬한다.
    usize kept = 0;
    for (usize index = 0; index < pending_.Size(); ++index) {
        if (generations_[pending_[index]] < maxGeneration_) {
            pending_[kept++] = pending_[index];
        }
    }

    (void)pending_.TryResize(kept);
    pending_.Sort([](uint32 left, uint32 right) noexcept { return left > right; });

    // 두 내림차순 목록을 뒤에서부터 merge한다(작은 값이 끝 — 확보한 용량 안).
    (void)available_.TryResize(availableCount + kept);
    usize from = availableCount;
    usize pendingLeft = kept;
    usize to = availableCount + kept;
    while (pendingLeft > 0) {
        if (from > 0 && available_[from - 1] < pending_[pendingLeft - 1]) {
            available_[--to] = available_[--from];
        } else {
            available_[--to] = pending_[--pendingLeft];
        }
    }

    pending_.Clear();
    return Result<void>::Success();
}

bool RenderIdAllocator::IsAlive(SlotHandle handle) const noexcept {
    return !handle.IsNull() && handle.index < generations_.Size() && alive_[handle.index] &&
           generations_[handle.index] == handle.generation;
}

} // namespace rocks::render
