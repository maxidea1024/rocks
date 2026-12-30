#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorAssetOpen.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <TerrainEditor/TerrainEditorPaintLayers.h>
#include <TerrainTools/World/TerrainLayerReading.h>

namespace rocks {

Result<void> TerrainEditorPaintLayers::Find(const AssetId& layerInfo,
                                            TerrainPaintLayerBlend& out) noexcept {
    auto opened = TerrainEditorOpenAsset(services_, layerInfo);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    EditorPackageSet& set = *opened.Value().set;
    return TerrainLayerReading::ReadBlend(set.Registry(), set.Access(),
                                          opened.Value().representative, out);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
