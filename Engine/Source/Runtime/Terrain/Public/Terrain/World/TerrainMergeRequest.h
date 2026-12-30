#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Object/ObjectHandle.h>
#include <Terrain/World/TerrainMergeKind.h>

namespace rocks {

// component 하나의 병합 예약이다(Docs/Design/Terrain 2.7절 TN2c2a). TakeMergeRequests가
// TerrainMergeBatch에 칸 키 행 우선 순서로 담는다.
//
// - component: 예약한 TerrainComponent handle.
// - kind: 예약한 종류(OR로 합친 표지).
//
// 사용 예:
//   for (const TerrainMergeRequest& request : batch.components) {
//       if (HasTerrainMergeKind(request.kind, TerrainMergeKind::Heightmap)) { ... }
//   }
//
// 에디터 데이터 빌드에만 있다. 수명: 값이다(handle은 꺼낸 뒤 파괴될 수 있다 — 처리하는 쪽이 빌릴
// 때 확인한다).
struct TerrainMergeRequest {
    ObjectHandle component{};
    TerrainMergeKind kind = TerrainMergeKind::None;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
