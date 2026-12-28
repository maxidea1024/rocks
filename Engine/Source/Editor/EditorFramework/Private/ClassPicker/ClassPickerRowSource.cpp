#include "ClassPickerRowSource.h"

#include "ClassPickerList.h"
#include "ClassPickerRow.h"

namespace rocks::editor {

ClassPickerRowSource::ClassPickerRowSource(ClassPickerList& list) noexcept : list_(list) {
}

uint32 ClassPickerRowSource::RootCount() const noexcept {
    return static_cast<uint32>(list_.ShownCount());
}

uint64 ClassPickerRowSource::RootKey(uint32 index) const noexcept {
    return list_.KeyAt(index);
}

Result<SharedPtr<ui::Element>> ClassPickerRowSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<ClassPickerRow>::TryMake(allocator, allocator, list_.Shaper());
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> ClassPickerRowSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    const ClassChoice* choice = list_.FindByKey(item.key);
    return choice != nullptr ? ui::StaticElementCast<ClassPickerRow>(row).Bind(*choice)
                             : Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::editor
