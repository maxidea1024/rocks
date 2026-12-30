#pragma once

#include <Core/Math/IntVector.h>

namespace rocks {

// 지형 정점 좌표의 사각형이다(Docs/Design/Terrain 5.5절 — UE FLandscapeEditDataInterface의 X1·Y1·
// X2·Y2). min·max 모두 포함하고, 값 배열은 행 우선(y 바깥, x 안)으로 (max.x − min.x + 1) ×
// (max.y − min.y + 1)개다. min이 max보다 크면 받는 함수가 InvalidArgument로 거부한다.
//
// 사용 예: TerrainVertexRect rect{IntVec2(0, 0), IntVec2(63, 63)}; // 63 quad component 하나
struct TerrainVertexRect {
    IntVec2 min;
    IntVec2 max;
};

} // namespace rocks
