#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

// World 병합 처리 한 번(TerrainWorldMerge::Process)의 선택이다(Docs/Design/Terrain 5.7절
// TN2d4c2).
//
// - deferFieldWrites: 참이면 EditObjects로 쓰는 필드(cachedLocalBox·mipToMipMaxDeltas·
//   weightmapLayerAllocations)를 쓰지 않는다. 진행 중 InteractiveEdit 동안은 다른 EditObjects가
//   Busy라서다(끄는 동안 병합). 높이·법선은 편집 데이터에 넣고, 경계 값이 바뀌는 component는
//   Heightmap 예약을, 0 아닌 칠 layer 집합이 배치와 달라지는 component는 merged weight를 그대로
//   두고 Weightmap 예약을 되돌린다(TerrainMergeOutcome::deferredComponents — 오류가 아니다).
//
// 사용 예(끄는 동안):
//   TerrainWorldMergeOptions options;
//   options.deferFieldWrites = true;
//   auto merged = TerrainWorldMerge::Process(world, guid, paintLayers, world.Access(), options);
struct TerrainWorldMergeOptions {
    bool deferFieldWrites = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
