#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>

// 병합 함수가 출력과 입력 평면의 겹침(제자리 병합)을 거부할 때 쓰는 도우미다(Docs/Design/Terrain
// 5.3절 — 출력은 어느 입력 평면과도 겹치면 안 된다).
namespace rocks::terrain_merge_spans {

// 두 평면의 byte 범위가 겹치는지 본다. 서로 다른 배열의 포인터를 직접 비교하지 않도록 정수 주소의
// 차이로만 판정한다(끝 주소 계산의 넘침도 없다). 빈 평면은 겹치지 않는다.
template <typename A, typename B>
bool PlanesOverlap(Span<A> a, Span<B> b) noexcept {
    if (a.IsEmpty() || b.IsEmpty()) {
        return false;
    }

    const uptr aBegin = reinterpret_cast<uptr>(a.Data());
    const uptr bBegin = reinterpret_cast<uptr>(b.Data());
    const usize aBytes = a.Size() * sizeof(A);
    const usize bBytes = b.Size() * sizeof(B);
    return aBegin <= bBegin ? bBegin - aBegin < aBytes : aBegin - bBegin < bBytes;
}

} // namespace rocks::terrain_merge_spans
