#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/IntVector.h>

namespace rocks {

// 지형 바닥이 바뀐 정점의 사각형이다(Docs/Design/Terrain 6.7절). 지형 정점 좌표이고 min과 max를
// 모두 포함한다. 지형의 모양은 이 정점들의 둘레 삼각형까지 바뀌므로, 위에 놓인 것을 찾을 때는
// 사방으로 한 칸을 넓힌다.
//
// 사용 예:
//   const Vec3d local = frame.InverseTransformPoint(instance);   // frame = TerrainToWorld(guid)
//   const bool isTouched = local.x >= area.min.x - 1 && local.x <= area.max.x + 1 &&
//                          local.y >= area.min.y - 1 && local.y <= area.max.y + 1;
//
// 에디터 데이터 빌드에만 있다.
struct TerrainHeightsArea {
    IntVec2 min;
    IntVec2 max;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
