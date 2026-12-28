#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 스크립트 brush의 단(TerrainBrushStageData)이 component 하나에서 바꾼 칠 layer 하나다(Docs/Design/
// Terrain 18.5절). 구멍도 칠 layer다. 평면은 component 정점 (CSQ + 1)²개를 행 우선으로 둔다.
//
// 에디터 데이터 빌드에만 있다.
struct TerrainBrushStageWeights {
    AssetId layerInfo;
    // 결과를 만든 입력 weight의 해시다. 지금 입력과 다르면 결과가 낡았다.
    ContentHash input;
    // brush가 낸 weight다. 입력과 모두 같으면 비었다.
    Array<uint8> weights{TerrainAllocator()};
    // 결과를 만든 입력이다. 저장하지 않는다. 비었으면 모른다(레벨을 새로 열었다).
    Array<uint8> inputWeights{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
