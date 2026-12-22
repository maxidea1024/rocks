#include "AssetStamp.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>

// 에셋 표식 읽기다(Docs/Design/Ignis 14.9.10절).
namespace rocks::bake_validity {

AssetStamp ReadAssetStamp(const EditorPackageSet& packages, AssetId asset) noexcept {
    AssetStamp stamp;
    if (const EditorPackageInfo* info = packages.Find(asset)) {
        if (info->dirty || info->unsaved || info->missing) {
            stamp.kind = AssetStamp::Kind::Edited;
            stamp.package = info->package;
            stamp.generation = info->generation;
            return stamp;
        }

        stamp.kind = AssetStamp::Kind::File;
        stamp.file = info->fingerprint;
        return stamp;
    }

    const AssetIndex* index = packages.Index();
    if (index == nullptr) {
        return stamp;
    }

    // 같은 id가 둘이면 열 수도 없으므로 없는 것과 같다.
    auto entry = index->FindById(asset);
    if (entry) {
        stamp.kind = AssetStamp::Kind::File;
        stamp.file = entry.Value()->fingerprint;
    }

    return stamp;
}

} // namespace rocks::bake_validity
