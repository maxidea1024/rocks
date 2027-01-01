#include <Foliage/Cells/FoliageCellGrid.h>

#include <Core/Math/MathUtility.h>

namespace rocks {

Result<IntVec2> FoliageCellGrid::CellAt(const Vec3d& location, int32 gridSize) noexcept {
    if (gridSize <= 0 || !location.IsFinite()) {
        return Result<IntVec2>::Failure(ErrorCode::InvalidArgument);
    }

    const double size = static_cast<double>(gridSize);
    IntVec2 cell;
    if (!math::TryFloorToInt32(location.x / size, cell.x) ||
        !math::TryFloorToInt32(location.y / size, cell.y)) {
        return Result<IntVec2>::Failure(ErrorCode::CapacityExceeded);
    }

    return Result<IntVec2>::Success(cell);
}

Vec3d FoliageCellGrid::Center(const IntVec2& cell, int32 gridSize) noexcept {
    const double size = static_cast<double>(gridSize);
    return Vec3d((static_cast<double>(cell.x) + 0.5) * size,
                 (static_cast<double>(cell.y) + 0.5) * size, 0.0);
}

} // namespace rocks
