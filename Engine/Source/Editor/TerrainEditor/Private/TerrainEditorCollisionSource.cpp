#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorAssetOpen.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <TerrainEditor/TerrainEditorCollisionSource.h>
#include <TerrainTools/World/TerrainLayerReading.h>

namespace rocks {

Result<void> TerrainEditorCollisionSource::FindLayer(const AssetId& layerInfo,
                                                     TerrainCollisionLayer& out) noexcept {
    auto opened = TerrainEditorOpenAsset(services_, layerInfo);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    EditorPackageSet& set = *opened.Value().set;
    return TerrainLayerReading::ReadCollision(set.Registry(), set.Access(),
                                              opened.Value().representative, out);
}

Result<void> TerrainEditorCollisionSource::FindBodyMaterial(const AssetId& physicalMaterial,
                                                            BodyMaterial& out) noexcept {
    auto opened = TerrainEditorOpenAsset(services_, physicalMaterial);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    EditorPackageSet& set = *opened.Value().set;
    return TerrainLayerReading::ReadBodyMaterial(set.Registry(), set.Access(),
                                                 opened.Value().representative, out);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
