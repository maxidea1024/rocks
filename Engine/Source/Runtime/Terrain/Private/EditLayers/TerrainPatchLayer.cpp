// 패치 edit layer의 능력 질의(Docs/Design/Terrain 15.2절 — UE ULandscapePatchEditLayer).
#include <Terrain/EditLayers/TerrainPatchLayer.h>

namespace rocks {

bool TerrainPatchLayer::SupportsTargetType(TerrainToolTargetType type) const noexcept {
    (void)type;
    return true;
}

bool TerrainPatchLayer::NeedsPersistentTextures() const noexcept {
    return false;
}

bool TerrainPatchLayer::SupportsMultiple() const noexcept {
    return true;
}

StringView TerrainPatchLayer::DefaultName() const noexcept {
    return "Patches";
}

TerrainHeightBlendMode TerrainPatchLayer::HeightBlendMode() const noexcept {
    return TerrainHeightBlendMode::AlphaBlend;
}

} // namespace rocks
