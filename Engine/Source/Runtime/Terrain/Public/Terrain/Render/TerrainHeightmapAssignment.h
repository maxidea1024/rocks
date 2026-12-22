#pragma once

#include <Object/ObjectHandle.h>
#include <Terrain/Render/TerrainHeightmapSlot.h>

namespace rocks {

// component 하나에 넣을 heightmap 자리다(TerrainProxy::SetHeightmaps의 항목).
struct TerrainHeightmapAssignment {
    // 그 proxy가 소유한 TerrainComponent다.
    ObjectHandle component{};
    // 넣을 자리다. heightmap이 null이면 그 component의 렌더 자료를 비운다.
    TerrainHeightmapSlot slot;
};

} // namespace rocks
