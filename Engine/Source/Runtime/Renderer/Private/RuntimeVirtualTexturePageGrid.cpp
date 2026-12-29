#include <Renderer/RuntimeVirtualTexturePageGrid.h>

#include <Core/Math/MathUtility.h>

#include "PowerOfTwo.h"

namespace rocks::render {

namespace {

// 한 축에 놓는 칸의 최대 수다.
int32 CellsPerAxis(const graphics::DeviceLimits& limits, uint32 paddedTileSize) noexcept {
    if (paddedTileSize == 0 || paddedTileSize > limits.textureSize2D) {
        return 0;
    }

    const uint32 side =
        math::Min(limits.textureSize2D, static_cast<uint32>(RuntimeVirtualTexturePageGridSide));
    return 1 << FloorLog2(math::Max(side / paddedTileSize, 1u));
}

} // namespace

uint32 RuntimeVirtualTexturePageGrid::Capacity(const graphics::DeviceLimits& limits,
                                               uint32 paddedTileSize) noexcept {
    const int32 cells = CellsPerAxis(limits, paddedTileSize);
    return static_cast<uint32>(cells * cells);
}

RuntimeVirtualTexturePageGrid
RuntimeVirtualTexturePageGrid::Make(const graphics::DeviceLimits& limits, uint32 paddedTileSize,
                                    uint32 pages) noexcept {
    RuntimeVirtualTexturePageGrid grid;
    if (pages == 0 || pages > Capacity(limits, paddedTileSize)) {
        return grid;
    }

    grid.cellSize = static_cast<int32>(paddedTileSize);
    grid.cells = IntVec2(1, 1);
    // 두 축을 번갈아 두 배로 하므로 어느 축도 한도를 넘지 않는다.
    while (static_cast<uint32>(grid.cells.x * grid.cells.y) < pages) {
        int32& axis = grid.cells.x <= grid.cells.y ? grid.cells.x : grid.cells.y;
        axis *= 2;
    }

    return grid;
}

IntVec2 RuntimeVirtualTexturePageGrid::UsedSize(uint32 pages) const noexcept {
    if (IsEmpty() || pages == 0) {
        return IntVec2(0, 0);
    }

    const int32 count = math::Min(static_cast<int32>(pages), cells.x * cells.y);
    const int32 rows = (count + cells.x - 1) / cells.x;
    return IntVec2(math::Min(count, cells.x) * cellSize, rows * cellSize);
}

} // namespace rocks::render
