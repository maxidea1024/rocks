#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Math/IntVector.h>

namespace rocks {

struct TerrainEditLayerData;

// 새 칸의 layer 항목(cell)이 이웃 항목의 높이 alpha와 칠 weight를 겹치는 정점에서 이어 받게
// 한다(Docs/Design/ Terrain 7.9.3절). 겹친 정점은 두 component의 값이 같아야 한다. 안쪽은 0으로
// 둔다. offset은 칸에서 이웃까지의 칸 차이이고 각 성분은 −1, 0, 1이다(0, 0은 아니다). 겹치는 정점의
// 값이 모두 기본값인 평면은 만들지 않는다.
//
// 오류: 평면의 할당 실패는 OutOfMemory다. 그때 cell에는 일부만 옮긴 값이 남는다.
//
// 사용 예:
//   ContinueTerrainEdgeValues(leftNeighbor, IntVec2(-1, 0), componentSizeQuads, entry);
Result<void> ContinueTerrainEdgeValues(const TerrainEditLayerData& neighbor, IntVec2 offset,
                                       int32 componentSizeQuads,
                                       TerrainEditLayerData& cell) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
