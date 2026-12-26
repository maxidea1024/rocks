#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace sandbox::mountain {

// 웅덩이를 채울 때 다음에 볼 정점을 낮은 순서로 꺼내는 이진 힙이다. 높이가 같으면 번호가 작은 것이
// 먼저라 꺼내는 순서가 넣은 순서와 관계없다.
class MountainOpenSet {
public:
    explicit MountainOpenSet(rocks::Allocator& allocator) noexcept;

    bool IsEmpty() const noexcept {
        return entries_.IsEmpty();
    }

    void Clear() noexcept {
        entries_.Clear();
    }

    rocks::Result<void> Push(float height, rocks::int32 vertex) noexcept;

    // 가장 낮은 정점을 꺼낸다. 비어 있지 않아야 한다.
    rocks::int32 Pop() noexcept;

private:
    struct Entry {
        float height = 0.0f;
        rocks::int32 vertex = 0;
    };

    static bool Before(const Entry& a, const Entry& b) noexcept {
        return a.height != b.height ? a.height < b.height : a.vertex < b.vertex;
    }

    rocks::Array<Entry> entries_;
};

} // namespace sandbox::mountain
