#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Terrain/Layers/TerrainTargetLayerOrder.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 지형에 저장한 칠 layer 목록의 보이는 차례다(Docs/Design/Terrain 8.10.5절). Terrain의
// targetLayerOrder, isTargetLayerOrderDescending, targetLayerCustomOrder와 같다.
//
// 사용 예:
//   TerrainTargetLayerOrdering ordering;
//   if (ReadTerrainTargetLayerOrdering(world, terrain, ordering)) {
//       ordering.isDescending = !ordering.isDescending;
//       (void)SetTerrainTargetLayerOrdering(world, terrain, ordering);
//   }
struct TerrainTargetLayerOrdering {
    TerrainTargetLayerOrder order = TerrainTargetLayerOrder::Default;
    // 거꾸로 보인다. Custom에서는 듣지 않는다.
    bool isDescending = false;
    // Custom에서 보일 차례다. 목록에 없는 이름이 있어도 된다. 다른 차례를 고른 동안에도 남아
    // 있다가 Custom으로 돌아오면 쓴다.
    Array<Name> names{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
