#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Terrain/TerrainSizing.h>

namespace rocks {

// 지형을 region으로 나누는 격자다(Docs/Design/Terrain 9.8.2절 — UE FCellCoord::GetCellCoord). 칸
// 하나가 한 변 sizeInComponents개의 component를 갖는다. 격자의 원점은 지형의 (0, 0) component다.
//
// 사용 예:
//   const TerrainRegionGrid grid{2};
//   grid.CellOf(IntVec2(-1, 3)) == IntVec2(-1, 1);
//   grid.SectionBaseOf(IntVec2(-1, 1), 63) == IntVec2(-126, 126);
struct ROCKS_TERRAINTOOLS_API TerrainRegionGrid {
    // 새 지형의 기본 격자다(UE WorldPartitionGridSize).
    static constexpr int32 DefaultSize = 2;
    static constexpr int32 MaxSize = TerrainSizing::MaxComponentsPerSide;

    int32 sizeInComponents = 0;

    // 격자 크기로 쓸 수 있는 값인지다. 0은 region을 두지 않는다는 뜻이다.
    static constexpr bool IsValidSize(int32 size) noexcept {
        return size >= 0 && size <= MaxSize;
    }

    constexpr bool HasRegions() const noexcept {
        return sizeInComponents > 0;
    }

    // component 칸이 든 region 칸이다. 음수에서도 내린다. HasRegions()여야 한다(계약).
    IntVec2 CellOf(IntVec2 component) const noexcept;

    // region 칸의 sectionBase다(지형 정점 좌표).
    IntVec2 SectionBaseOf(IntVec2 cell, int32 componentSizeQuads) const noexcept;
};

} // namespace rocks
