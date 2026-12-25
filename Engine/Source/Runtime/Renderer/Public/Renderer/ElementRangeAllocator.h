#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::render {

// 이어진 원소 구간 하나다.
struct ElementRange {
    uint32 first = 0;
    uint32 count = 0;

    bool operator==(const ElementRange&) const noexcept = default;
};

// 버퍼 하나를 이어진 구간으로 나눠 주는 할당자다(UE FSpanAllocator). 앞에서부터 맞는 첫 빈 구간을
// 주고, 놓은 구간은 이웃과 합친다. 끝의 빈 구간은 크기를 줄인다.
//
// 사용 예:
//   auto first = ranges.Allocate(count);       // 버퍼는 ranges.Size() 원소 이상이어야 한다
//   ranges.Free(first.Value(), count);
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API ElementRangeAllocator {
public:
    // capacity는 원소 수 상한이다.
    ElementRangeAllocator(Allocator& allocator, uint32 capacity) noexcept;

    // count(1 이상)개를 준다. 오류: 0이면 InvalidArgument, 상한을 넘으면 CapacityExceeded, 할당
    // 실패(모두 그대로).
    Result<uint32> Allocate(uint32 count) noexcept;

    // Allocate가 준 구간을 놓는다. 할당하지 않는다.
    void Free(uint32 first, uint32 count) noexcept;

    // 쓰는 구간의 끝(버퍼가 가져야 할 원소 수)과 준 원소 수다.
    uint32 Size() const noexcept {
        return size_;
    }

    uint32 AllocatedCount() const noexcept {
        return allocated_;
    }

private:
    // 빈 구간이다(first 오름차순, 서로 닿지 않는다).
    Array<ElementRange> free_;
    uint32 capacity_;
    uint32 size_ = 0;
    uint32 allocated_ = 0;
    // 준 구간 수다(놓을 때 빈 구간이 이보다 많아질 수 없다).
    uint32 live_ = 0;
};

} // namespace rocks::render
