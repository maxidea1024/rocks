#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 병합 결과에서 칠 layer 하나의 최종 8 bit weight 평면이다(Docs/Design/Terrain 2.3절 `merged`·5.3절
// 3). 평면은 component 정점 (CSQ + 1)²개를 행 우선으로 둔다. 에디터 데이터 빌드에만 있다.
struct TerrainMergedWeights {
    AssetId layerInfo;
    Array<uint8> weights{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
