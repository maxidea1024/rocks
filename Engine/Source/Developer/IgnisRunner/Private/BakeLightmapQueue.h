#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>

namespace rocks::ignis {

// 계산할 라이트맵 단위를 먼저 구울 할당부터 꺼내는 대기열이다(Docs/Design/Ignis 14.20.3절).
//
// 예:
//   BakeLightmapQueue queue(allocator);
//   queue.Fill(units, pending, allocationCount);
//   while (!queue.IsEmpty()) {
//       queue.Take(priority, 16, batch);
//   }
class BakeLightmapQueue {
public:
    explicit BakeLightmapQueue(Allocator& allocator) noexcept
        : units_(allocator), ranges_(allocator) {
    }

    // units의 라이트맵 단위 가운데 pending(번호 오름차순)을 넣는다. 한 번 부른다.
    //
    // 실패: OutOfMemory.
    ROCKS_IGNISRUNNER_API ErrorCode Fill(Span<const BakeWorkUnit> units, Span<const uint32> pending,
                                         usize allocationCount) noexcept;

    bool IsEmpty() const noexcept {
        return left_ == 0;
    }

    // 할당에 남은 단위가 있는지다.
    bool Has(uint32 allocation) const noexcept {
        return ranges_[allocation].next < ranges_[allocation].end;
    }

    // 단위를 count개까지 꺼내 out을 그 번호로 바꾼다. priority에 있는 할당의 것이 그 순서로
    // 먼저이고 나머지는 번호 순서다. 한 할당의 단위는 out에 이어져 있다.
    //
    // 실패: OutOfMemory. 실패하면 대기열을 더 쓰지 않는다.
    ROCKS_IGNISRUNNER_API ErrorCode Take(Span<const uint32> priority, usize count,
                                         Array<uint32>& out) noexcept;

private:
    // units_ 안 할당 하나의 남은 구간이다.
    struct Range {
        usize next = 0;
        usize end = 0;
    };

    void TakeFrom(uint32 allocation, usize count, Array<uint32>& out) noexcept;

    Array<uint32> units_;
    Array<Range> ranges_;
    // 이보다 앞의 할당에는 남은 단위가 없다.
    uint32 firstAllocation_ = 0;
    usize left_ = 0;
};

} // namespace rocks::ignis
