#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditorPackageStamp.h"

#include <AssetDatabase/EditorPackageSet.h>

namespace rocks::editor {

EditorPackageStamp StampEditorPackage(const EditorPackageSet& packages, AssetId id) noexcept {
    EditorPackageStamp stamp{.id = id};
    if (const EditorPackageInfo* info = packages.Find(id)) {
        stamp.generation = info->generation;
        stamp.edited = info->dirty;
    }

    if (const AssetIndex* index = packages.Index()) {
        if (auto entry = index->FindById(id)) {
            stamp.saved = entry.Value()->fingerprint;
        }
    }

    return stamp;
}

bool SameEditorPackageContent(const EditorPackageStamp& left,
                              const EditorPackageStamp& right) noexcept {
    return left.id == right.id && left.saved == right.saved && left.edited == right.edited &&
           (!left.edited || left.generation == right.generation);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
