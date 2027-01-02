#include "AssetBrowserAssetLookup.h"

#include "AssetBrowserModel.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>

namespace rocks::editor {

AssetId FindAssetOfViewKey(const AssetBrowserModel& model, uint64 key) noexcept {
    const AssetBrowserViewEntry entry = model.FindEntryByViewKey(key);
    return entry.IsValid() && !entry.folder ? model.ItemAt(entry.index).id : AssetId{};
}

bool HasUnsavedChanges(EditorAssetSession& session, AssetId asset) noexcept {
    const EditorPackageInfo* info = asset.IsNull() ? nullptr : session.Packages().Find(asset);
    return info != nullptr && info->dirty && !info->readOnly && !info->writeProtected;
}

} // namespace rocks::editor
