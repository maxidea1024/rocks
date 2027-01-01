#include "AssetContentStamp.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>

namespace rocks::bake_validity {

bool IsDerivedAsset(const EditorPackageSet& packages, AssetId asset) noexcept {
    if (const EditorPackageInfo* info = packages.Find(asset)) {
        return info->derived;
    }

    const AssetIndex* index = packages.Index();
    if (index == nullptr) {
        return false;
    }

    auto entry = index->FindById(asset);
    return entry && entry.Value()->derived;
}

AssetId DerivedAssetSource(const EditorPackageSet& packages, AssetId derived) noexcept {
    const AssetIndex* index = packages.Index();
    const DerivedAssetRecipe* recipe =
        index != nullptr ? index->FindDerivedRecipe(derived) : nullptr;
    return recipe != nullptr ? recipe->source : AssetId{};
}

AssetContentStamp ReadAssetContentStamp(const EditorPackageSet& packages, AssetId asset) noexcept {
    AssetContentStamp stamp;
    stamp.asset = ReadAssetStamp(packages, asset);
    if (IsDerivedAsset(packages, asset)) {
        stamp.source = DerivedAssetSource(packages, asset);
    }

    if (!stamp.source.IsNull()) {
        stamp.sourceStamp = ReadAssetStamp(packages, stamp.source);
    }

    return stamp;
}

} // namespace rocks::bake_validity
