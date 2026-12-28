#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/ElementRangeAllocator.h>

namespace rocks::render {

// GPU 버퍼의 행을 이어진 구간으로 나눠 준다(Docs/Design/Renderer 55.4절). 가장 낮은 빈 구간부터
// 준다. 놓은 구간은 바로 다시 주지 않고, 놓은 프레임 + 프레임 slot 수 이후에만 다시 준다(22.7절
// 격리). 낱개 행은 길이 1인 구간이다.
//
// 사용 예(프레임마다):
//   (void)rows.Reserve(takes, releases);      // 이 프레임의 Take와 Release가 실패하지 않게 한다
//   rows.ReturnReleased(frame);               // 격리가 끝난 구간을 빈 구간으로 돌린다
//   rows.Release(ElementRange{first, count}, frame);
//   if (auto first = rows.Take(count); first != GpuRowRanges::None) { ... }
//
// 스레드: 렌더 lane 전용이다(동기화 없음).
class ROCKS_RENDERER_API GpuRowRanges {
public:
    // 줄 구간이 없다는 값이다.
    static constexpr uint32 None = 0xFFFF'FFFFu;

    GpuRowRanges(Allocator& allocator, uint32 capacity, uint32 frameSlots) noexcept;

    // 다음 takes번의 Take와 releases번의 Release, 그리고 ReturnReleased가 할당하지 않게 한다. 오류:
    // 할당 실패(그대로).
    Result<void> Reserve(usize takes, usize releases) noexcept;

    // 이어진 count(1 이상)행의 첫 행이다. 들어갈 곳이 없으면 None이다. Reserve가 자리를 잡지 않은
    // Take는 할당에 실패해도 None이다.
    uint32 Take(uint32 count) noexcept;

    bool CanTake(uint32 count) const noexcept {
        return ranges_.CanAllocate(count);
    }

    // 구간을 놓는다. frame은 부를 때마다 같거나 커진다.
    void Release(const ElementRange& range, uint64 frame) noexcept;

    // 놓은 프레임 + 프레임 slot 수 ≤ frame인 구간을 돌려준다.
    void ReturnReleased(uint64 frame) noexcept;

    // 용량을 올린다(작은 값은 무시한다).
    void RaiseCapacity(uint32 capacity) noexcept {
        ranges_.RaiseCapacity(capacity);
    }

    uint32 Capacity() const noexcept {
        return ranges_.Capacity();
    }

    // 지금까지 준 가장 큰 행 + 1이다. 줄지 않는다.
    uint32 HighWater() const noexcept {
        return highWater_;
    }

    // 주었거나 격리 중인 행을 뺀 행 수다.
    uint32 FreeCount() const noexcept {
        return ranges_.Capacity() - ranges_.AllocatedCount();
    }

    // 격리 중인 행 수다.
    uint32 HeldCount() const noexcept {
        return held_;
    }

private:
    struct ReleasedRange {
        ElementRange range;
        uint64 frame = 0;
    };

    ElementRangeAllocator ranges_;
    // 놓은 구간이다(놓은 순서). 앞에서부터 돌아간다.
    Array<ReleasedRange> released_;
    // 이번에 돌려줄 구간이다(정렬용).
    Array<ElementRange> returning_;
    uint32 frameSlots_;
    uint32 highWater_ = 0;
    uint32 held_ = 0;
};

} // namespace rocks::render
