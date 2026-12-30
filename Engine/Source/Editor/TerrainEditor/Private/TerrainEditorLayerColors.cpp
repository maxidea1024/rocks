#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorAssetOpen.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <TerrainEditor/TerrainEditorLayerColors.h>
#include <TerrainTools/World/TerrainLayerReading.h>

namespace rocks {

Result<LinearColor> TerrainEditorLayerColors::Find(const AssetId& layerInfo) noexcept {
    auto opened = TerrainEditorOpenAsset(services_, layerInfo);
    if (!opened) {
        return Result<LinearColor>::Failure(opened.Error());
    }

    EditorPackageSet& set = *opened.Value().set;
    return TerrainLayerReading::ReadUsageColor(set.Registry(), set.Access(),
                                               opened.Value().representative);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
