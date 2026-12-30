#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorAssetName.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

Result<void> ReadAssetName(const EditorPackageSet& packages, AssetId asset, String& out) noexcept {
    out.Clear();
    StringView path;
    if (const AssetIndex* index = packages.Index(); index != nullptr) {
        if (auto entry = index->FindById(asset)) {
            path = entry.Value()->path.View();
        }
    }

    if (path.IsEmpty()) {
        const EditorPackageInfo* info = packages.Find(asset);
        path = info != nullptr ? info->logicalPath.View() : StringView();
    }

    if (path.IsEmpty()) {
        return Result<void>::Success();
    }

    auto parsed = ParseLogicalPath(out.GetAllocator(), path);
    return parsed ? out.TryAssign(parsed.Value().Name()) : Result<void>::Failure(parsed.Error());
}

Result<void> ReadAssetName(EditorPackageSet& packages, ObjectHandle object, String& out) noexcept {
    out.Clear();
    auto outermost = packages.Registry().GetOutermost(packages.Access(), object);
    if (!outermost) {
        return Result<void>::Failure(outermost.Error());
    }

    const EditorPackageInfo* info = packages.FindByPackage(outermost.Value());
    return info != nullptr ? ReadAssetName(packages, info->id, out) : Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
