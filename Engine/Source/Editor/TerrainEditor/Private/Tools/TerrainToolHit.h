#pragma once

#include <Core/Math/Vector2.h>

namespace rocks {

// 도구가 포인터 아래에서 찾은 자리다.
struct TerrainToolHit {
    // 지형 좌표(quad)다. 지형 밖의 더할 수 있는 칸이면 component 범위를 벗어난 값이다.
    Vec2d position;
    // 지형 로컬 높이(cm)다.
    double height = 0.0;
    // ray 매개변수다(맞힌 점 = 원점 + distance × 방향).
    double distance = 0.0;
};

} // namespace rocks
