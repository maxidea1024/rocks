#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Object/AssetId.h>

namespace rocks {

class TerrainHeightChanges;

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
    // 같은 LOD 그룹의 다른 지형을 보지 않는다(9.3.1절 "끄는 동안"). 경계 법선은 저장된 줄로
    // 구하고, 줄을 바꾸거나 다른 지형의 병합을 예약하지 않는다. 지형의 위치를 끄는 동안에 쓰고,
    // 놓은 뒤 그룹 지형을 다시 견준다(TerrainEditorGroupWatch).
    bool holdGroups = false;
    // 병합을 예약한 다른 지형의 GUID를 더한다(비우지 않는다 — 같은 지형은 처리 한 번에 하나다).
    // 처리가 실패해도 그때까지 예약한 것이 들어 있다. null이면 모으지 않는다.
    Array<Guid>* groupTerrains = nullptr;
    // 로드되지 않아 이번에 패치가 빠진 레벨을 더한다(15.7절 — 이미 있으면 더하지 않는다). 부르는
    // 쪽이 레벨의 이름을 찾아 알린다. null이면 처리가 레벨의 id로 Warning을 남긴다.
    Array<AssetId>* missingPatchLevels = nullptr;
    // 앞의 병합 결과와 높이나 구멍이 달라진 곳을 더한다(6.7절). 처리가 실패해도 그때까지 바꾼 것이
    // 들어 있다. 부르는 쪽이 모아 두었다가 알린다. null이면 견주지 않는다.
    TerrainHeightChanges* heightChanges = nullptr;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
