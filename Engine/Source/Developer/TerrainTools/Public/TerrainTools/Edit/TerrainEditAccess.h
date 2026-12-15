#pragma once

#include <Base/Types.h>

namespace rocks {

// TerrainEditData 읽기·쓰기 한 번의 결과다(Docs/Design/Terrain 5.5절 TN1e 세부).
//
// - skippedVertices: 사각형 정점 가운데 어느 component에도 없는 정점 수. 읽기는 그 자리 값을
//   바꾸지 않고 쓰기는 그 자리 값을 버린다.
struct TerrainEditAccess {
    usize skippedVertices = 0;
};

} // namespace rocks
