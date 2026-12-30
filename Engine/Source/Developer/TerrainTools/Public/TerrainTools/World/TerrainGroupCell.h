#pragma once

#include <Base/Guid.h>
#include <Core/Math/IntVector.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 그룹 이웃의 component 하나다(TerrainGroupNeighbors::FindCell).
struct TerrainGroupCell {
    Guid terrainGuid{};
    ObjectHandle component{};
    // 그 지형에서의 칸이다.
    IntVec2 key{};
};

} // namespace rocks
