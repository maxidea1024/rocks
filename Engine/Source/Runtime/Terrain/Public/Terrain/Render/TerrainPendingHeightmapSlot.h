#pragma once

#include <Core/Math/IntVector.h>
#include <Terrain/Render/TerrainHeightmapSlot.h>

namespace rocks {

// 아직 등록되지 않은 component에 줄 heightmap 자리다(Docs/Design/Terrain 3.10.3절 "Tryout").
// 복제본 proxy가 들고 있다가 sectionBase가 같은 component가 등록될 때 넘긴다.
struct TerrainPendingHeightmapSlot {
    IntVec2 sectionBase{};
    TerrainHeightmapSlot slot;
};

} // namespace rocks
