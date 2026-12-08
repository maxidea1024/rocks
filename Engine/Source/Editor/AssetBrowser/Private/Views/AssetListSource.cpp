#include "AssetListSource.h"

#include "AssetBrowserRow.h"

namespace rocks::editor {

AssetListSource::AssetListSource(const AssetBrowserModel& model,
                                 SharedPtr<ui::TextShaper> shaper) noexcept
    : model_(model), shaper_(Move(shaper)) {
}

uint32 AssetListSource::RootCount() const noexcept {
    return static_cast<uint32>(model_.ItemCount());
}

uint64 AssetListSource::RootKey(uint32 index) const noexcept {
    return uint64{index} + 1;
}

Result<SharedPtr<ui::Element>> AssetListSource::CreateRow(Allocator& allocator) noexcept {
    constexpr bool TreeRow = false;
    auto row = SharedPtr<AssetBrowserRow>::TryMake(allocator, allocator, shaper_, TreeRow);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    if (auto ready = row.Value()->Initialize(); !ready) {
        return Result<SharedPtr<ui::Element>>::Failure(ready.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(row.Value());
}

Result<void> AssetListSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    if (item.key == 0 || item.key > model_.ItemCount()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return ui::StaticElementCast<AssetBrowserRow>(row).Bind(
        item, model_.ItemAt(static_cast<usize>(item.key - 1)).Name());
}

void AssetListSource::SetRowSelected(ui::Element& row, ui::TableItem, bool selected) noexcept {
    ui::StaticElementCast<AssetBrowserRow>(row).SetSelected(selected);
}

} // namespace rocks::editor
