#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Terrain/Components/TerrainWeightmapAllocation.h>
#include <Terrain/Render/TerrainHeightmapSlot.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 아직 등록되지 않은 component에 줄 렌더 자료다(Docs/Design/Terrain 3.10.3절 "Tryout"). 복제본
// proxy가 들고 있다가 sectionBase가 같은 component가 등록될 때 넘긴다.
struct TerrainPendingRenderData {
    IntVec2 sectionBase{};
    TerrainHeightmapSlot slot;
    // weightmap 묶음(TerrainWeightmaps)의 재료다. hasWeightmaps가 거짓이면 묶음이 없다. 복제본을
    // 읽을 때는 World 이름 pool이 없으므로 layer 이름은 layerNames에 글로 두고(allocations와 같은
    // 순서, 빈 글은 이름 없음), component가 등록될 때 pool의 이름으로 바꾼다.
    bool hasWeightmaps = false;
    Array<TerrainWeightmapAllocation> allocations{TerrainAllocator()};
    Array<String> layerNames{TerrainAllocator()};
    Array<SharedPtr<TerrainRenderTexture>> weightmapTextures{TerrainAllocator()};
};

} // namespace rocks
