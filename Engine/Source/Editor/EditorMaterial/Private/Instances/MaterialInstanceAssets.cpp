#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceAssets.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <EditorFramework/Shell/AppliedDependencyOpener.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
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

Result<MaterialRootSubstitute> FindAppliedMaterialRoot(EditorPackageSet& packages,
                                                       AppliedAssetReader* applied,
                                                       ObjectHandle material) noexcept {
    using Outcome = Result<MaterialRootSubstitute>;
    if (applied == nullptr || material.IsNull()) {
        return Outcome::Success(MaterialRootSubstitute{});
    }

    ObjectRegistry& registry = packages.Registry();
    ObjectHandle root = material;
    for (usize step = 0; step < MaxMaterialInstanceChain; ++step) {
        auto lease = registry.Resolve<MaterialInstance>(packages.Access(), root);
        auto instance =
            lease ? lease.Value().Get() : Result<MaterialInstance*>::Failure(lease.Error());
        if (!instance) {
            break;
        }

        root = instance.Value()->parent.Handle();
    }

    if (root.IsNull()) {
        return Outcome::Success(MaterialRootSubstitute{});
    }

    uint64 opens = 0;
    AppliedDependencyOpener opener(packages, opens, applied, AssetId{});
    auto read = opener.Substitute(root);
    return read ? Outcome::Success(MaterialRootSubstitute{.from = root, .to = read.Value()})
                : Outcome::Failure(read.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
