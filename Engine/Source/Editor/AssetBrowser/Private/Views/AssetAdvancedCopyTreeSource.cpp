#include "AssetAdvancedCopyTreeSource.h"

#include "../Actions/AssetAdvancedCopyPlan.h"
#include "AssetAdvancedCopyReport.h"
#include "AssetAdvancedCopyTreeRow.h"

namespace rocks::editor {

AssetAdvancedCopyTreeSource::AssetAdvancedCopyTreeSource(AssetAdvancedCopyReport& report) noexcept
    : report_(report) {
}

uint32 AssetAdvancedCopyTreeSource::RootCount() const noexcept {
    return static_cast<uint32>(report_.Plan().Roots().Size());
}

uint64 AssetAdvancedCopyTreeSource::RootKey(uint32 index) const noexcept {
    return KeyOfRow(report_.Plan().Roots()[index]);
}

uint32 AssetAdvancedCopyTreeSource::ChildCount(uint64 parent) const noexcept {
    const AssetAdvancedCopyPlan& plan = report_.Plan();
    const uint32 row = RowOfKey(parent);
    return row < plan.RowCount() ? static_cast<uint32>(plan.Row(row).children.Size()) : 0;
}

uint64 AssetAdvancedCopyTreeSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    return KeyOfRow(report_.Plan().Row(RowOfKey(parent)).children[index]);
}

Result<SharedPtr<ui::Element>>
AssetAdvancedCopyTreeSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<AssetAdvancedCopyTreeRow>::TryMake(allocator, allocator, report_);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> AssetAdvancedCopyTreeSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<AssetAdvancedCopyTreeRow>(row).Bind(item);
}

void AssetAdvancedCopyTreeSource::SetRowSelected(ui::Element& row, ui::TableItem,
                                                 bool selected) noexcept {
    ui::StaticElementCast<AssetAdvancedCopyTreeRow>(row).SetSelected(selected);
}

} // namespace rocks::editor
