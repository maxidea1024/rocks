#include "AssetFolderSource.h"

#include "AssetBrowserRow.h"

namespace rocks::editor {

AssetFolderSource::AssetFolderSource(const AssetBrowserModel& model,
                                     SharedPtr<ui::TextShaper> shaper) noexcept
    : model_(model), shaper_(Move(shaper)) {
}

uint32 AssetFolderSource::RootCount() const noexcept {
    return static_cast<uint32>(model_.RootCount());
}

uint64 AssetFolderSource::RootKey(uint32 index) const noexcept {
    return model_.Folder(model_.RootAt(index))->viewKey;
}

uint32 AssetFolderSource::ChildCount(uint64 parent) const noexcept {
    const AssetBrowserFolder* folder = model_.Folder(model_.FindFolderByViewKey(parent));
    return folder != nullptr ? static_cast<uint32>(folder->children.Size()) : 0u;
}

uint64 AssetFolderSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    const AssetBrowserFolder* folder = model_.Folder(model_.FindFolderByViewKey(parent));
    return model_.Folder(folder->children[index])->viewKey;
}

Result<SharedPtr<ui::Element>> AssetFolderSource::CreateRow(Allocator& allocator) noexcept {
    constexpr bool TreeRow = true;
    auto row = SharedPtr<AssetBrowserRow>::TryMake(allocator, allocator, shaper_, TreeRow);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    if (auto ready = row.Value()->Initialize(); !ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(row.Value());
}

Result<void> AssetFolderSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    const AssetBrowserFolder* folder = model_.Folder(model_.FindFolderByViewKey(item.key));
    if (folder == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ui::StaticElementCast<AssetBrowserRow>(row).Bind(item, folder->Name());
}

void AssetFolderSource::SetRowSelected(ui::Element& row, ui::TableItem, bool selected) noexcept {
    ui::StaticElementCast<AssetBrowserRow>(row).SetSelected(selected);
}

} // namespace rocks::editor
