#include "AssetBrowserFavoriteSource.h"

#include "AssetBrowserFolderRow.h"
#include "AssetBrowserView.h"

namespace rocks::editor {

uint32 AssetBrowserFavoriteSource::RootCount() const noexcept {
    return static_cast<uint32>(view_.ShownFavorites().Size());
}

uint64 AssetBrowserFavoriteSource::RootKey(uint32 index) const noexcept {
    const Span<const uint64> keys = view_.ShownFavorites();
    return index < keys.Size() ? keys[index] : 0;
}

Result<SharedPtr<ui::Element>>
AssetBrowserFavoriteSource::CreateRow(Allocator& allocator) noexcept {
    return MakeAssetBrowserFolderRow(allocator, view_);
}

Result<void> AssetBrowserFavoriteSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<AssetBrowserFolderRow>(row).Bind(item);
}

} // namespace rocks::editor
