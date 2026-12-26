#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks::detail {

// 자른 선을 이어 만든 닫힌 줄들이다(Docs/Design/DynamicMesh 3.5절). 점은 끝점 번호다: 선 i의 시작은
// 2i, 끝은 2i + 1이다.
struct SliceLoopSet {
    explicit SliceLoopSet(Allocator& allocator) noexcept : points(allocator), ends(allocator) {
    }

    usize Count() const noexcept {
        return ends.Size();
    }

    Span<const uint32> Loop(usize index) const noexcept {
        const usize first = index == 0 ? 0 : ends[index - 1];
        return points.View().Slice(first, ends[index] - first);
    }

    // 줄마다 이어서 놓은 끝점 번호와, 줄마다 끝나는 자리다.
    Array<uint32> points;
    Array<usize> ends;
    // 닫히지 않아 버린 줄의 수다.
    usize openChains = 0;
};

// 같은 자리나 허용 거리(0.01 cm) 안에서 만나는 끝점을 이어 닫힌 줄을 모은다. endpoints는 선마다
// 둘이고 유한해야 한다. 줄은 서로 가로지르지 않지만, 한 줄이 같은 점을 두 번 지날 수 있다(바깥
// 윤곽에 한 점으로 닿은 구멍). 점이 셋보다 적은 줄은 넣지 않는다.
//
// out은 비어 있어야 한다. 오류: 할당 실패 OutOfMemory(out의 내용은 뜻이 없다).
Result<void> FindSliceLoops(Span<const Vec2d> endpoints, SliceLoopSet& out) noexcept;

} // namespace rocks::detail
