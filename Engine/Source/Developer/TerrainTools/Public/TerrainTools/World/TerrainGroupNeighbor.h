#pragma once

#include <Base/Guid.h>
#include <Core/Math/IntVector.h>

namespace rocks {

// 가장자리를 맞댈 수 있는 같은 LOD 그룹의 지형 하나다(Docs/Design/Terrain 9.3.1절).
struct TerrainGroupNeighbor {
    Guid terrainGuid{};
    // 칸 번호의 차이다. 보는 지형의 칸 = 이 지형의 칸 + keyOffset.
    IntVec2 keyOffset{};
};

} // namespace rocks
