#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorAssetOpen.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Error.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <TerrainEditor/TerrainEditorPaintLayers.h>

namespace rocks {

Result<void> TerrainEditorPaintLayers::Find(const AssetId& layerInfo,
                                            TerrainPaintLayerBlend& out) noexcept {
    auto opened = TerrainEditorOpenAsset(services_, layerInfo);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    EditorPackageSet& set = *opened.Value().set;
    auto info =
        set.Registry().Resolve<TerrainLayerInfo>(set.Access(), opened.Value().representative);
    if (!info) {
        return Result<void>::Failure(TerrainEditorAssetClassError(info.Error()));
    }

    auto pointer = info.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    return pointer.Value()->MakePaintLayerBlend(out);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
