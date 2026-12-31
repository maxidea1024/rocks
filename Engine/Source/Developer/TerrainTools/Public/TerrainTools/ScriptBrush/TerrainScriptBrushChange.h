#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

// 스크립트 brush 하나에 쓸 값이다(Docs/Design/Terrain 18.9절). 비운 것은 그대로 둔다. 붙이는 것은
// TerrainScriptBrushBinding, 차례를 바꾸는 것은 TerrainScriptBrushOrder가 이것으로 한다.
struct TerrainScriptBrushChange {
    // 붙을 지형의 주인 Actor다. null이면 지형에서 뗀다.
    Optional<ObjectHandle> terrain;
    Optional<Guid> editLayer;
    Optional<int32> order;
    bool marksPlaced = false;
    // 지형을 바꾸는지다.
    Optional<bool> isVisible;
    // 바꾸는 종류다.
    Optional<bool> affectsHeight;
    Optional<bool> affectsWeights;
    Optional<bool> affectsVisibility;
};

// change의 값을 EditObjects 한 번(출처 Tool)으로 쓴다. 열린 Transaction이 있으면 기록된다. 이미 그
// 값인 필드는 넣지 않고, 쓸 것이 없으면 아무것도 하지 않는다. 오류: brush를 읽지 못한 오류, 지형을
// 가리키는 참조를 만들지 못한 오류, EditObjects의 오류. 예:
//   TerrainScriptBrushChange change;
//   change.isVisible = false;
//   auto written = WriteTerrainScriptBrush(world, brush, change);
ROCKS_TERRAINTOOLS_API Result<void>
WriteTerrainScriptBrush(World& world, ObjectHandle brush,
                        const TerrainScriptBrushChange& change) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
