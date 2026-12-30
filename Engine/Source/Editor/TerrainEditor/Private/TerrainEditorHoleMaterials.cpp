#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorAssetOpen.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Error.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <TerrainEditor/TerrainEditorHoleMaterials.h>
#include <TerrainMaterial/TerrainMaterialHoles.h>

namespace rocks {

Result<TerrainHoleMasking> TerrainEditorHoleMaterials::Find(const AssetId& material) noexcept {
    auto opened = TerrainEditorOpenAsset(services_, material);
    if (!opened) {
        return Result<TerrainHoleMasking>::Failure(opened.Error());
    }

    EditorPackageSet& set = *opened.Value().set;
    auto masking =
        ResolveTerrainHoleMasking(set.Registry(), set.Access(), opened.Value().representative);
    if (!masking) {
        return Result<TerrainHoleMasking>::Failure(TerrainEditorAssetClassError(masking.Error()));
    }

    return masking;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
