#include "AssetBrowserAssetLookup.h"

#include "AssetBrowserModel.h"

#include <AssetDatabase/AssetIndex.h>

namespace rocks::editor {

AssetId FindAssetOfViewKey(Allocator& allocator, const AssetIndex& index,
                           const AssetBrowserModel& model, uint64 key) noexcept {
    const AssetBrowserViewEntry entry = model.FindEntryByViewKey(key);
    if (!entry.IsValid() || entry.folder || model.ItemAt(entry.index).pending) {
        return AssetId{};
    }

    auto path = ParseLogicalPath(allocator, model.ItemAt(entry.index).path.View());
    if (!path) {
        return AssetId{};
    }

    auto found = index.FindByPath(path.Value());
    return found ? found.Value()->id : AssetId{};
}

} // namespace rocks::editor
