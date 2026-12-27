#pragma once

#include <Base/NumericLimits.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 이웃한 삼각형이 없는 변이다.
inline constexpr uint16 NoAnimationBlendTriangle = NumericLimits<uint16>::Max();

// 표본 셋을 이은 삼각형이다(Docs/Design/AnimationBlend 4.2절). 꼭짓점은 반시계 방향이고, 변 i는
// 꼭짓점 i에서 다음 꼭짓점까지다.
struct AnimationBlendTriangle {
    static constexpr uint32 VertexCount = 3;

    // 꼭짓점의 표본 번호다.
    uint16 samples[VertexCount] = {};
    // 변마다 건너편 삼각형의 번호다. 둘레의 변이면 NoAnimationBlendTriangle이다.
    uint16 neighbors[VertexCount] = {NoAnimationBlendTriangle, NoAnimationBlendTriangle,
                                     NoAnimationBlendTriangle};
    // 변마다 바깥쪽 단위 법선이다(범위로 나눈 좌표).
    Vec2d normals[VertexCount];
};

} // namespace rocks
