#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FontAssetName.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Text/Path.h>

namespace rocks::editor {

StringView FontAssetName(const EditorPackageSet& packages, AssetId asset) noexcept {
    StringView path;
    if (const AssetIndex* index = packages.Index()) {
        if (const auto entry = index->FindById(asset)) {
            path = entry.Value()->path.View();
        }
    }

    if (const EditorPackageInfo* info = packages.Find(asset); path.IsEmpty() && info != nullptr) {
        path = info->logicalPath.View();
    }

    const auto name = Path::FileName(path, PathStyle::Posix);
    return name ? name.Value() : StringView{};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
