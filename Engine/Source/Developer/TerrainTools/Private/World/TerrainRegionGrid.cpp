// 지형을 region으로 나누는 격자(Docs/Design/Terrain 9.8.2절).
#include <Core/Assert.h>
#include <TerrainTools/World/TerrainRegionGrid.h>

namespace rocks {

namespace {

int32 RegionGridFloorDivide(int32 value, int32 divisor) noexcept {
    const int32 quotient = value / divisor;
    return value % divisor < 0 ? quotient - 1 : quotient;
}

} // namespace

IntVec2 TerrainRegionGrid::CellOf(IntVec2 component) const noexcept {
    ROCKS_ASSERT(HasRegions());
    return IntVec2(RegionGridFloorDivide(component.x, sizeInComponents),
                   RegionGridFloorDivide(component.y, sizeInComponents));
}

IntVec2 TerrainRegionGrid::SectionBaseOf(IntVec2 cell, int32 componentSizeQuads) const noexcept {
    const int32 quads = sizeInComponents * componentSizeQuads;
    return IntVec2(cell.x * quads, cell.y * quads);
}

} // namespace rocks
