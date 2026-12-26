#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Render/TerrainHeightmapSlot.h>
#include <Terrain/Render/TerrainWeightmaps.h>

namespace rocks {

// component 하나에 넣을 렌더 자료다(TerrainProxy::SetRenderData의 항목).
struct TerrainRenderDataAssignment {
    // 그 proxy가 소유한 TerrainComponent다.
    ObjectHandle component{};
    // 넣을 heightmap 자리다. heightmap이 null이면 그 component의 렌더 자료를 비운다.
    TerrainHeightmapSlot slot;
    // 넣을 weightmap 묶음이다. null이면 칠 layer 없이 그린다.
    SharedPtr<const TerrainWeightmaps> weightmaps;
};

} // namespace rocks
