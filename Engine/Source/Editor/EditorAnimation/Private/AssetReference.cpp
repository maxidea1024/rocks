#include "AssetReference.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/ProjectLayout.h>

namespace rocks::editor {

bool CanReferenceAsset(const EditorPackageSet& packages, AssetId from, AssetId to) noexcept {
    const EditorPackageInfo* const own = packages.Find(from);
    if (own == nullptr) {
        return false;
    }

    // 저장과 같은 차례다. 아직 저장하지 않은 에셋은 색인에 없다.
    if (const EditorPackageInfo* const opened = packages.Find(to)) {
        return packages.Layout().CanReference(own->mount, opened->mount);
    }

    const AssetIndex* const index = packages.Index();
    return index != nullptr && index->FindById(to) && index->CanReference(own->mount, to);
}

} // namespace rocks::editor
