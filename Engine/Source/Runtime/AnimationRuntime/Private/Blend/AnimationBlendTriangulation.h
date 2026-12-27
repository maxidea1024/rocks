#pragma once

#include <Animation/Blend/AnimationBlendDiagonal.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

// 애니메이션 블렌드의 삼각 분할이다(Docs/Design/AnimationBlend 4.2절).
namespace rocks::animation_blend_detail {

// 삼각 분할의 점 하나다.
struct TriangulationPoint {
    // 축 값이다. 방향과 축에 나란한지는 이것으로 본다.
    Vec2d position;
    // 범위로 나눈 좌표다. 외접원 판정에 쓴다.
    Vec2d normalized;
    uint16 sample = 0;
};

// 꼭짓점 셋의 점 번호다. 반시계 방향이다.
struct TriangleVertices {
    static constexpr uint32 Count = 3;

    uint16 points[Count] = {};
};

// points를 y, x 순서로 정렬하고 들로네 삼각형을 만든 뒤, 직사각형의 대각선을 diagonal에 맞춘다
// (UE FDelaunayTriangleGenerator와 같은 순서와 조건). triangles의 번호는 정렬한 points의 번호다.
//
// 계약: 점은 3개 이상 AnimationBlendMaxSamples개 이하이고, 같은 위치가 없으며, 모두 한 직선 위에
// 있지 않다. triangles는 비어 있다. 오류: 할당 실패.
Result<void> TriangulateAnimationBlend(Span<TriangulationPoint> points,
                                       AnimationBlendDiagonal diagonal,
                                       Array<TriangleVertices>& triangles) noexcept;

} // namespace rocks::animation_blend_detail
