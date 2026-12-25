#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceAssets.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

Result<AssetId> MaterialAssetIdOf(EditorPackageSet& packages, ObjectHandle asset) noexcept {
    if (asset.IsNull()) {
        return Result<AssetId>::Success(AssetId{});
    }

    auto package = packages.Registry().GetOutermost(packages.Access(), asset);
    if (!package) {
        return Result<AssetId>::Failure(package.Error());
    }

    const EditorPackageInfo* info = packages.FindByPackage(package.Value());
    return info != nullptr ? Result<AssetId>::Success(info->id)
                           : Result<AssetId>::Failure(ErrorCode::NotFound);
}

Result<ObjectHandle> OpenMaterialAsset(EditorPackageSet& packages, AssetId id) noexcept {
    if (id.IsNull()) {
        return Result<ObjectHandle>::Success(ObjectHandle{});
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(packages, opens);
    auto package = opener.Open(id, nullptr);
    if (!package) {
        return Result<ObjectHandle>::Failure(package.Error());
    }

    return packages.Registry().FindChild(packages.Access(), package.Value(), StringView());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
