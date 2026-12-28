// edit layer 객체 → TN1e 입력 상태 변환(Docs/Design/Terrain 5.2절 TN2a 세부).
#include <Base/Compiler.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <TerrainTools/Edit/TerrainEditLayerState.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
Result<void> MakeTerrainEditLayerState(const TerrainEditLayer& layer,
                                       TerrainEditLayerState& out) noexcept {
    if (auto valid = layer.Validate(); !valid) {
        return valid;
    }

    // guid가 없는 layer는 편집 소스 데이터와 이을 수 없다(만드는 조작 전의 layer).
    if (layer.guid == Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.layerGuid = layer.guid;
    out.heightBlendMode = layer.HeightBlendMode();
    out.heightAlpha = layer.AlphaForTargetType(TerrainToolTargetType::Heightmap);
    out.visible = layer.visible;
    out.locked = layer.locked;
    out.supportsEditingTools = layer.SupportsEditingTools();
    out.storesData = layer.NeedsPersistentTextures();
    return Result<void>::Success();
}
#endif

} // namespace rocks
