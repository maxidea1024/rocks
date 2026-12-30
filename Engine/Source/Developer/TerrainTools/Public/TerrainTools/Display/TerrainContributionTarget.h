#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Object/AssetId.h>

namespace rocks {

// Layer Contribution 보기 모드가 보일 대상이다(Docs/Design/Terrain 7.8.2절): edit layer 하나의
// 높이나 칠 layer 하나의 weight다.
//
// 사용 예:
//   display.SetContribution(terrainGuid, {.editLayer = layerGuid});              // 높이
//   display.SetContribution(terrainGuid, {.editLayer = layerGuid, .layerInfo = rock});  // 칠
struct TerrainContributionTarget {
    // 볼 edit layer의 GUID다(TerrainEditLayer::layerGuid). null이면 기여가 없다.
    Guid editLayer{};
    // 볼 칠 layer다. null이면 높이다.
    AssetId layerInfo{};

    bool operator==(const TerrainContributionTarget&) const noexcept = default;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
