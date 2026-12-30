#pragma once

#include <TerrainTools/Region/TerrainPasteMode.h>
#include <TerrainTools/Region/TerrainRegionBox.h>
#include <TerrainTools/Region/TerrainRegionHeightFit.h>

namespace rocks {

// 복사본을 붙이는 방법이다(PasteTerrainRegion).
struct TerrainRegionPasteOptions {
    // 복사본이 채울 상자다. 복사할 때와 크기가 다르면 늘이거나 줄인다.
    TerrainRegionBox box;
    TerrainRegionHeightFit heights;
    TerrainPasteMode mode = TerrainPasteMode::Both;
};

} // namespace rocks
