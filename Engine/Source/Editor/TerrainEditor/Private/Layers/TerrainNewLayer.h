#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// New 도구에서 고른 머티리얼의 칠 layer 하나와 그 값이다(Docs/Design/Terrain 8.10.6절 TN8e3).
// TerrainNewLayerEditing::Collect가 채운다.
struct TerrainNewLayer {
    // World의 이름과 그 글자다. 도구 설정은 글자로 찾는다.
    Name name{};
    String text{TerrainAllocator()};
    // 정하지 않았거나 그 에셋이 지워졌으면 null이다.
    AssetId layerInfo{};
    // 함께 가져올 weight 파일이다. 정하지 않았으면 비어 있다.
    String file{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
