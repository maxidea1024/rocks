#pragma once

#include <Core/Math/Vector2.h>

namespace rocks::ignis {

// texel 좌표로 옮긴 라이트맵 삼각형이다. 표본점(BakeTexelPoints)과 tile 목록(BakeTileTriangles)이
// 같은 좌표와 같은 범위를 쓰게 한곳에 둔다.
struct BakeTexelTriangle {
    Vec2d corners[3];
    // UV에서 도는 방향이다(+1 또는 −1).
    double orientation = 1.0;
};

// from에서 to로 가는 선의 왼쪽이면 양수다.
inline double BakeTexelEdge(const Vec2d& from, const Vec2d& to, const Vec2d& point) noexcept {
    return (to.x - from.x) * (point.y - from.y) - (to.y - from.y) * (point.x - from.x);
}

} // namespace rocks::ignis
