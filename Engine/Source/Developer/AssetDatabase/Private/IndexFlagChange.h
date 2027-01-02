#pragma once

#include <AssetDatabase/AssetIndex.h>

namespace rocks::asset_index_detail {

// 게시를 확정할 때 바꿀 항목의 표시 하나다(duplicatePath나 duplicateId).
struct IndexFlagChange {
    AssetIndexEntry* entry = nullptr;
    bool AssetIndexEntry::* flag = nullptr;
    bool value = false;
};

} // namespace rocks::asset_index_detail
