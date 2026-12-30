#pragma once

#include "OutlineCurve.h"

namespace rocks::text::detail {

// 두 점을 같은 꼭짓점으로 보는 거리(글꼴 단위)다. 원본 점은 정수라 서로 섞이지 않는다.
inline constexpr double OutlineVertexTolerance = 1.0 / 64.0;

// 두 곡선이 만나는 점이다. 한 곡선이 자신과 만나면 curveA와 curveB가 같다.
struct OutlineHit {
    uint32 curveA = 0;
    uint32 curveB = 0;
    double tA = 0.0;
    double tB = 0.0;
    OutlinePoint point = {};
};

// 구간끼리 만나는 점을 모두 찾아 out에 쓴다(Docs/Design/Font 14.8절 2항). 두 곡선이 함께 쓰는
// 끝점도 들어가고 같은 점이 여러 번 나올 수 있다. 부르는 쪽이 꼭짓점으로 묶는다. 처음부터 끝까지
// 같은 두 곡선은 건너뛴다. 구간·교점·나누는 횟수의 상한을 넘으면 거짓이다. 오류: 할당 실패
// OutOfMemory.
Result<bool> FindOutlineHits(const OutlineCurves& outline, Array<OutlineHit>& out) noexcept;

} // namespace rocks::text::detail
