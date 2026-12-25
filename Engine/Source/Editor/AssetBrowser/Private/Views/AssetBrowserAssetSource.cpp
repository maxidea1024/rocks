#include "AssetBrowserAssetSource.h"

#include "AssetBrowserAssetRow.h"
#include "AssetBrowserRowHost.h"

namespace rocks::editor {

AssetBrowserAssetSource::AssetBrowserAssetSource(AssetBrowserRowHost& view,
                                                 AssetBrowserViewMode mode) noexcept
    : view_(view), mode_(mode) {
}

uint32 AssetBrowserAssetSource::RootCount() const noexcept {
    return static_cast<uint32>(view_.Shown().Size());
}

uint64 AssetBrowserAssetSource::RootKey(uint32 index) const noexcept {
    const Span<const uint64> shown = view_.Shown();
    return index < shown.Size() ? shown[index] : 0;
}

Result<SharedPtr<ui::Element>> AssetBrowserAssetSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<AssetBrowserAssetRow>::TryMake(allocator, allocator, view_, mode_);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> AssetBrowserAssetSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<AssetBrowserAssetRow>(row).Bind(item);
}

void AssetBrowserAssetSource::SetRowSelected(ui::Element& row, ui::TableItem,
                                             bool selected) noexcept {
    ui::StaticElementCast<AssetBrowserAssetRow>(row).SetSelected(selected);
}

void AssetBrowserAssetSource::ReleaseRow(ui::Element& row, ui::TableItem) noexcept {
    ui::StaticElementCast<AssetBrowserAssetRow>(row).ReleaseThumbnail();
}

} // namespace rocks::editor
