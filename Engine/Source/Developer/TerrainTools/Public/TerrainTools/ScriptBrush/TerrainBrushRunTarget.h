#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Brushes/TerrainBrushTarget.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 단 하나를 돌릴 때 그리는 대상 하나다(TerrainBrushStageRun): 높이, 칠 layer 하나, 또는 구멍.
struct TerrainBrushRunTarget {
    TerrainBrushTarget kind = TerrainBrushTarget::Height;
    // 칠 layer다(구멍 포함). 높이면 null이다.
    AssetId layerInfo;
    // Weight일 때 지형에서의 칠 layer 이름이다. 그 밖에는 비었다.
    String layerName{TerrainAllocator()};
    // 이 대상을 바꾸는 brush다. 그리는 차례다.
    Array<ObjectHandle> brushes{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
