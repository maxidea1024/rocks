#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// brush들이 component 하나의 칠 layer 하나에 낸 결과다. 두 평면의 길이는 component의 정점 수다.
struct TerrainBrushStagePaintResult {
    AssetId layerInfo;
    Array<uint8> input{TerrainAllocator()};
    Array<uint8> output{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
