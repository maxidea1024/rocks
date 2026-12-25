#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Renderer/ElementRangeAllocator.h>

namespace rocks::render {

// GPU 표에서 바뀐 원소를 모아 이어진 구간으로 내는 목록이다. 올릴 때까지 쌓인다.
//
// 사용 예:
//   (void)dirty.Mark(row);                  // 같은 번호를 여러 번 넣어도 된다
//   (void)dirty.BuildRanges(rowCount);      // 갱신 끝에 한 번
//   for (const ElementRange& range : dirty.Ranges()) { ... }
//   dirty.Clear();                          // 올린 뒤
//
// 스레드: 렌더 lane 전용이다.
class ROCKS_RENDERER_API DirtyElementList {
public:
    explicit DirtyElementList(Allocator& allocator) noexcept
        : elements_(allocator), ranges_(allocator) {
    }

    // 다음 count번의 Mark가 실패하지 않게 한다. 오류: 할당 실패.
    Result<void> Reserve(usize count) noexcept {
        return elements_.TryEnsureCapacity(elements_.Size() + count);
    }

    // 오류: 할당 실패(그대로).
    Result<void> Mark(uint32 element) noexcept {
        return elements_.TryPushBack(element);
    }

    // 중복과 elementCount 이상인 번호를 거르고 구간(오름차순, 겹치지 않음)을 만든다. 오류: 할당
    // 실패(표시는 남는다).
    Result<void> BuildRanges(uint32 elementCount) noexcept;

    // 마지막 BuildRanges의 구간이다.
    Span<const ElementRange> Ranges() const noexcept {
        return ranges_.View();
    }

    void Clear() noexcept {
        elements_.Clear();
        ranges_.Clear();
    }

private:
    Array<uint32> elements_;
    Array<ElementRange> ranges_;
};

} // namespace rocks::render
