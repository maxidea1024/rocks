#include "AssetBrowserAssetLookup.h"

#include "AssetBrowserModel.h"

namespace rocks::editor {

AssetId FindAssetOfViewKey(const AssetBrowserModel& model, uint64 key) noexcept {
    const AssetBrowserViewEntry entry = model.FindEntryByViewKey(key);
    return entry.IsValid() && !entry.folder ? model.ItemAt(entry.index).id : AssetId{};
}

} // namespace rocks::editor
