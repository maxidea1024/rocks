#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

namespace rocks {

// 식생을 나눠 담는 격자의 계산이다(Docs/Design/Foliage 8.4절). 칸은 위에서 본 정사각형이고 높이로는
// 나누지 않는다. 격자의 원점은 월드 원점이다.
//
// 사용 예:
//   auto cell = FoliageCellGrid::CellAt(hit.location, settings.gridSize);
//   if (cell) { const Vec3d center = FoliageCellGrid::Center(cell.Value(), settings.gridSize); }
struct FoliageCellGrid {
    // location이 든 칸이다. 경계는 큰 쪽 칸의 것이다. 오류: gridSize가 0 이하이거나 location이
    // 유한하지 않음 InvalidArgument, 칸 번호가 int32를 넘음 CapacityExceeded.
    ROCKS_FOLIAGE_API static Result<IntVec2> CellAt(const Vec3d& location, int32 gridSize) noexcept;

    // 칸의 가운데다(z = 0). 칸 액터가 놓이는 자리다.
    ROCKS_FOLIAGE_API static Vec3d Center(const IntVec2& cell, int32 gridSize) noexcept;
};

} // namespace rocks
