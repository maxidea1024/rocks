// 표준 edit layer의 능력 질의(Docs/Design/Terrain 5.2절 TN2a 세부 — UE ULandscapeEditLayer).
#include <Terrain/EditLayers/TerrainStandardLayer.h>

namespace rocks {

bool TerrainStandardLayer::SupportsTargetType(TerrainToolTargetType type) const noexcept {
    (void)type;
    return true;
}

bool TerrainStandardLayer::NeedsPersistentTextures() const noexcept {
    return true;
}

bool TerrainStandardLayer::SupportsEditingTools() const noexcept {
    return true;
}

bool TerrainStandardLayer::SupportsMultiple() const noexcept {
    return true;
}

bool TerrainStandardLayer::SupportsBeingCollapsedAway() const noexcept {
    return true;
}

bool TerrainStandardLayer::SupportsCollapsingTo() const noexcept {
    return true;
}

bool TerrainStandardLayer::SupportsScriptBrushes() const noexcept {
    return true;
}

StringView TerrainStandardLayer::DefaultName() const noexcept {
    return "Layer";
}

} // namespace rocks
