#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Render/TerrainWeightmaps.h>

namespace rocks {

// component 하나에 넣을 weightmap 묶음이다(TerrainProxy::SetWeightmaps의 항목). heightmap 자리는
// 그대로 둔다.
struct TerrainWeightmapsAssignment {
    // 그 proxy가 소유한 TerrainComponent다.
    ObjectHandle component{};
    // null이면 칠 layer 없이 그린다.
    SharedPtr<const TerrainWeightmaps> weightmaps;
};

} // namespace rocks
