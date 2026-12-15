// edit layer 객체 → TN1e 입력 상태 변환(Docs/Design/Terrain 5.2절 TN2a 세부).
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <TerrainTools/Edit/TerrainEditLayerState.h>

namespace rocks {

Result<void> MakeTerrainEditLayerState(const TerrainEditLayer& layer,
                                       TerrainEditLayerState& out) noexcept {
    if (auto valid = layer.Validate(); !valid) {
        return valid;
    }

    out.layerGuid = layer.guid;
    out.heightBlendMode = layer.HeightBlendMode();
    out.heightAlpha = layer.AlphaForTargetType(TerrainToolTargetType::Heightmap);
    out.visible = layer.visible;
    out.locked = layer.locked;
    out.supportsEditingTools = layer.SupportsEditingTools();
    return Result<void>::Success();
}

} // namespace rocks
