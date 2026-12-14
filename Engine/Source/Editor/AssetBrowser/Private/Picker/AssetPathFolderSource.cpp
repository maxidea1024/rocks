#include "AssetPathFolderSource.h"

#include "../Views/AssetBrowserFolderRow.h"
#include "AssetPathPicker.h"

namespace rocks::editor {

namespace {

// 쓸 수 있는 마운트 뿌리인지다(경로 선택기는 /Game만 — 38장 세부 5).
bool IsWritablePathRoot(const AssetBrowserModel& model, uint32 folder) noexcept {
    const AssetBrowserFolder* found = model.Folder(folder);
    return found != nullptr && found->mount == AssetMount::Game && !found->pending;
}

} // namespace

AssetPathFolderSource::AssetPathFolderSource(AssetPathPicker& picker) noexcept : picker_(picker) {
}

uint32 AssetPathFolderSource::RootCount() const noexcept {
    const AssetBrowserModel& model = picker_.Model();
    uint32 count = 0;
    for (usize at = 0; at < model.RootCount(); ++at) {
        count += IsWritablePathRoot(model, model.RootAt(at)) ? 1 : 0;
    }

    return count;
}

uint64 AssetPathFolderSource::RootKey(uint32 index) const noexcept {
    const AssetBrowserModel& model = picker_.Model();
    uint32 seen = 0;
    for (usize at = 0; at < model.RootCount(); ++at) {
        const uint32 root = model.RootAt(at);
        if (IsWritablePathRoot(model, root) && seen++ == index) {
            return model.Folder(root)->viewKey;
        }
    }

    return 0;
}

uint32 AssetPathFolderSource::ChildCount(uint64 parent) const noexcept {
    const AssetBrowserModel& model = picker_.Model();
    const AssetBrowserFolder* folder = model.Folder(model.FindFolderByViewKey(parent));
    if (folder == nullptr) {
        return 0;
    }

    uint32 count = 0;
    for (const uint32 child : folder->children) {
        count += model.Folder(child)->pending ? 0 : 1;
    }

    return count;
}

uint64 AssetPathFolderSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    const AssetBrowserModel& model = picker_.Model();
    const AssetBrowserFolder* folder = model.Folder(model.FindFolderByViewKey(parent));
    if (folder == nullptr) {
        return 0;
    }

    uint32 seen = 0;
    for (const uint32 child : folder->children) {
        const AssetBrowserFolder* found = model.Folder(child);
        if (!found->pending && seen++ == index) {
            return found->viewKey;
        }
    }

    return 0;
}

Result<SharedPtr<ui::Element>> AssetPathFolderSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<AssetBrowserFolderRow>::TryMake(allocator, allocator, picker_);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> AssetPathFolderSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<AssetBrowserFolderRow>(row).Bind(item);
}

void AssetPathFolderSource::SetRowSelected(ui::Element& row, ui::TableItem,
                                           bool selected) noexcept {
    ui::StaticElementCast<AssetBrowserFolderRow>(row).SetSelected(selected);
}

} // namespace rocks::editor
