#include "SaveContentListSource.h"

#include "SaveContentList.h"
#include "SaveContentListRow.h"

namespace rocks::editor {

SaveContentListSource::SaveContentListSource(SaveContentList& list) noexcept : list_(list) {
}

uint32 SaveContentListSource::RootCount() const noexcept {
    return static_cast<uint32>(list_.RowCount());
}

uint64 SaveContentListSource::RootKey(uint32 index) const noexcept {
    return SaveContentList::KeyOf(list_.RowAt(index));
}

Result<SharedPtr<ui::Element>> SaveContentListSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<SaveContentListRow>::TryMake(allocator, allocator, list_);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> SaveContentListSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<SaveContentListRow>(row).Bind(item);
}

} // namespace rocks::editor
