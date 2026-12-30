// 절차 edit layer 기반의 능력 질의(Docs/Design/Terrain 5.2절 TN2a 세부 — UE
// ULandscapeEditLayerProcedural).
#include <Terrain/EditLayers/TerrainProceduralLayer.h>

namespace rocks {

bool TerrainProceduralLayer::SupportsEditingTools() const noexcept {
    return false;
}

bool TerrainProceduralLayer::SupportsBeingCollapsedAway() const noexcept {
    return false;
}

bool TerrainProceduralLayer::SupportsCollapsingTo() const noexcept {
    return false;
}

bool TerrainProceduralLayer::SupportsScriptBrushes() const noexcept {
    return false;
}

} // namespace rocks
