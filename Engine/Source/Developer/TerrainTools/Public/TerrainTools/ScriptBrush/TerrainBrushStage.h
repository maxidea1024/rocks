#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 스크립트 brush의 단 하나다(Docs/Design/Terrain 18.5절): edit layer 하나와 그 layer의 값을 바꾸는
// brush들이다. 숨긴 것과 아무것도 바꾸지 않는 것은 들지 않는다.
struct TerrainBrushStage {
    Guid layer;
    // 높이를 바꾸는 brush가 있는지다. layer의 높이 alpha가 0이면 거짓이다.
    bool changesHeights = false;
    // 바꾸는 칠 layer다(구멍 포함). layer의 weight alpha가 0이면 구멍만 남는다.
    Array<AssetId> paintLayers{TerrainAllocator()};
    // 그리는 차례의 brush다.
    Array<ObjectHandle> brushes{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
