#include "AssetName.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

Result<void> ReadAssetName(const EditorPackageSet& packages, AssetId asset, String& out,
                           Allocator& allocator) noexcept {
    const AssetIndex* const index = packages.Index();
    auto entry = index != nullptr ? index->FindById(asset)
                                  : Result<const AssetIndexEntry*>::Failure(ErrorCode::NotFound);
    const EditorPackageInfo* const package = packages.Find(asset);
    if (!entry && package == nullptr) {
        return Result<void>::Failure(entry.Error());
    }

    auto path = ParseLogicalPath(allocator,
                                 entry ? entry.Value()->path.View() : package->logicalPath.View());
    return path ? out.TryAssign(path.Value().Name()) : Result<void>::Failure(path.Error());
}

Text ReadNameText(EditorPackageSet& packages, Name name) noexcept {
    NamePool* const names = packages.Registry().Names();
    if (names == nullptr || name.IsNone()) {
        return Text();
    }

    const auto acquired = names->Acquire(name);
    return acquired ? Text::FromValue(acquired.Value().View()) : Text();
}

} // namespace rocks::editor
