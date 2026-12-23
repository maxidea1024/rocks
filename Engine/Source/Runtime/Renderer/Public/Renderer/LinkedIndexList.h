#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::render {

// 색인을 잇는 양방향 목록이다. 색인마다 링크 하나를 두어 넣기·빼기가 O(1)이고, 자리를 먼저 잡으면
// 할당하지 않는다. 오래된 것이 앞에 오는 목록(버릴 순서, 다시 찍을 순서)에 쓴다.
//
// 사용 예:
//   (void)list.Reserve(count);        // 색인은 count보다 작다
//   list.PushBack(index);             // 이미 있으면 끝으로 옮긴다
//   while (list.First() != LinkedIndexList::NoIndex) { list.Remove(list.First()); }
//
// 스레드: 소유자의 스레드 전용이다.
class ROCKS_RENDERER_API LinkedIndexList {
public:
    static constexpr uint32 NoIndex = NumericLimits<uint32>::Max();

    explicit LinkedIndexList(Allocator& allocator) noexcept : links_(allocator) {
    }

    // [0, count) 색인의 자리를 잡는다. 줄이지 않는다. 오류: 할당 실패(그대로).
    Result<void> Reserve(uint32 count) noexcept;

    // 목록을 비운다. 자리는 남는다.
    void Clear() noexcept;

    bool Contains(uint32 index) const noexcept {
        return index < links_.Size() && links_[index].previous != Absent;
    }

    // 끝에 넣는다. 이미 있으면 끝으로 옮긴다. index는 잡은 자리 안이다.
    void PushBack(uint32 index) noexcept;

    // 뺀다. 없으면 아무것도 하지 않는다.
    void Remove(uint32 index) noexcept;

    // 맨 앞(가장 오래된) 색인이다. 비었으면 NoIndex다.
    uint32 First() const noexcept {
        return first_;
    }

    // 목록에 있는 색인의 다음이다. 끝이면 NoIndex다.
    uint32 Next(uint32 index) const noexcept {
        return links_[index].next;
    }

    uint32 Size() const noexcept {
        return size_;
    }

private:
    static constexpr uint32 Absent = NoIndex - 1;

    struct Link {
        uint32 previous = Absent;
        uint32 next = NoIndex;
    };

    Array<Link> links_;
    uint32 first_ = NoIndex;
    uint32 last_ = NoIndex;
    uint32 size_ = 0;
};

} // namespace rocks::render
