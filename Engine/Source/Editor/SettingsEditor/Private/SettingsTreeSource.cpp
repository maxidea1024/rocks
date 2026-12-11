#include "SettingsTreeSource.h"

#include "SettingsTreeRow.h"
#include "SettingsView.h"

namespace rocks::editor {

SettingsTreeSource::SettingsTreeSource(SettingsView& view) noexcept : view_(view) {
}

uint32 SettingsTreeSource::RootCount() const noexcept {
    return view_.CategoryCount();
}

uint64 SettingsTreeSource::RootKey(uint32 index) const noexcept {
    return SettingsTreeCategoryBit | index;
}

uint32 SettingsTreeSource::ChildCount(uint64 parent) const noexcept {
    return view_.CategorySectionCount(parent);
}

uint64 SettingsTreeSource::ChildKey(uint64 parent, uint32 index) const noexcept {
    return view_.CategorySectionKey(parent, index);
}

Result<SharedPtr<ui::Element>> SettingsTreeSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<SettingsTreeRow>::TryMake(allocator, allocator, view_);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> SettingsTreeSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<SettingsTreeRow>(row).Bind(item);
}

void SettingsTreeSource::SetRowSelected(ui::Element& row, ui::TableItem, bool selected) noexcept {
    ui::StaticElementCast<SettingsTreeRow>(row).SetSelected(selected);
}

} // namespace rocks::editor
