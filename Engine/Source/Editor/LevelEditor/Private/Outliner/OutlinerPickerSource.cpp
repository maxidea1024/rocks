#include "OutlinerPickerSource.h"

#include "OutlinerPicker.h"
#include "OutlinerPickerRow.h"

namespace rocks::editor {

OutlinerPickerSource::OutlinerPickerSource(OutlinerPicker& picker) noexcept : picker_(picker) {
}

uint32 OutlinerPickerSource::RootCount() const noexcept {
    return static_cast<uint32>(picker_.Entries().Size());
}

uint64 OutlinerPickerSource::RootKey(uint32 index) const noexcept {
    return OutlinerPicker::KeyOfIndex(index);
}

Result<SharedPtr<ui::Element>> OutlinerPickerSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<OutlinerPickerRow>::TryMake(allocator, allocator, picker_);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> OutlinerPickerSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<OutlinerPickerRow>(row).Bind(item);
}

} // namespace rocks::editor
