#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 복사한 칠 layer 하나의 weight다(TerrainRegionClip).
struct TerrainRegionClipLayer {
    AssetId layerInfo;
    // 샘플마다 하나이고 행 우선이다. 비어 있으면 모두 0이다(칠이 없는 layer).
    Array<uint8> weights{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
