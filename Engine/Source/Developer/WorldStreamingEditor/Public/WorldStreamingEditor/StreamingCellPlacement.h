#pragma once

#include <Base/Types.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <World/Streaming/StreamingGrid.h>

namespace rocks {

// 격자 안 공간 셀 하나의 자리다(UE URuntimePartitionLHGrid::FCellCoord).
struct StreamingCellPlacement {
    // 단계다. 셀 한 변은 grid.cellSize × 2^hierarchyLevel이다.
    uint8 hierarchyLevel = 0;
    // 단계 안 칸 번호다. 2D 격자의 z는 늘 0이다.
    int64 x = 0;
    int64 y = 0;
    int64 z = 0;

    bool operator==(const StreamingCellPlacement&) const noexcept = default;
};

// bounds(cm, 레벨 좌표)가 들어갈 셀이다(Docs/Design/WorldStreaming 3.3절 — UE
// FCellCoord::GetLevelForBox·GetCellCoords). 단계는 가장 긴 축을 덮는 가장 작은 단계이고, 한 단계
// 아래 셀 밖으로 나가는 길이가 cellSize / 4보다 작으면 그 아래 단계다. 자리는 중심이 정한다.
//
// 오류(InvalidArgument): grid.cellSize가 0 이하이거나 origin이 유한하지 않음, 유효하지 않은 bounds,
// 단계가 MaxStreamingCellLevel을 넘음, 칸 번호가 double이 정확히 담는 정수 범위를 넘음.
//
// 사용 예:
//   auto placed = PlaceInStreamingGrid(settings.streaming.mainGrid, actorBounds);
//   if (placed) {
//       const Box<double> cell = StreamingCellBounds(settings.streaming.mainGrid, placed.Value());
//   }
ROCKS_WORLDSTREAMINGEDITOR_API Result<StreamingCellPlacement>
PlaceInStreamingGrid(const StreamingGrid& grid, const Box<double>& bounds) noexcept;

// placement 셀의 칸 상자(cm)다. 2D 격자의 Z는 ±HalfWorldMax다(UE와 같다).
// placement는 같은 grid로 PlaceInStreamingGrid가 돌려준 값이어야 한다.
ROCKS_WORLDSTREAMINGEDITOR_API Box<double>
StreamingCellBounds(const StreamingGrid& grid, const StreamingCellPlacement& placement) noexcept;

} // namespace rocks
