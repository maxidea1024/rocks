// spline edit layer의 능력 질의(Docs/Design/Terrain 5.2절 TN2a 세부 — UE
// ULandscapeEditLayerSplines).
#include <Terrain/EditLayers/TerrainSplineLayer.h>

namespace rocks {

bool TerrainSplineLayer::SupportsTargetType(TerrainToolTargetType type) const noexcept {
    (void)type;
    return true;
}

bool TerrainSplineLayer::NeedsPersistentTextures() const noexcept {
    return true;
}

bool TerrainSplineLayer::SupportsEditingTools() const noexcept {
    return false;
}

bool TerrainSplineLayer::SupportsMultiple() const noexcept {
    return false;
}

bool TerrainSplineLayer::SupportsBeingCollapsedAway() const noexcept {
    return false;
}

bool TerrainSplineLayer::SupportsCollapsingTo() const noexcept {
    return true;
}

bool TerrainSplineLayer::SupportsScriptBrushes() const noexcept {
    return false;
}

StringView TerrainSplineLayer::DefaultName() const noexcept {
    return "Splines";
}

bool TerrainSplineLayer::SupportsAlphaForTargetType(TerrainToolTargetType type) const noexcept {
    (void)type;
    return false;
}

TerrainHeightBlendMode TerrainSplineLayer::HeightBlendMode() const noexcept {
    return TerrainHeightBlendMode::LegacyAlphaBlend;
}

} // namespace rocks
