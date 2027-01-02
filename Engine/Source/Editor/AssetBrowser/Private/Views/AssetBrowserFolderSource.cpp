#include "AssetBrowserFolderSource.h"

#include "AssetBrowserFolderRow.h"
#include "AssetBrowserView.h"

namespace rocks::editor {

AssetBrowserFolderSource::AssetBrowserFolderSource(AssetBrowserView& view) noexcept : view_(view) {
}

uint32 AssetBrowserFolderSource::RootCount() const noexcept {
    return 1;
}

uint64 AssetBrowserFolderSource::RootKey(uint32) const noexcept {
    return AssetBrowserAllViewKey;
}

uint32 AssetBrowserFolderSource::ChildCount(uint64 parent) const noexcept {
    return view_.FolderChildCount(parent);
}

uint64 AssetBrowserFolderSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    return view_.FolderChildKey(parent, index);
}

Result<SharedPtr<ui::Element>> AssetBrowserFolderSource::CreateRow(Allocator& allocator) noexcept {
    return MakeAssetBrowserFolderRow(allocator, view_);
}

Result<void> AssetBrowserFolderSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<AssetBrowserFolderRow>(row).Bind(item);
}

} // namespace rocks::editor
