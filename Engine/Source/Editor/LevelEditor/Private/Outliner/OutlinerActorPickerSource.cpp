#include "OutlinerActorPickerSource.h"

#include "OutlinerActorPicker.h"
#include "OutlinerActorPickerRow.h"

namespace rocks::editor {

OutlinerActorPickerSource::OutlinerActorPickerSource(OutlinerActorPicker& picker) noexcept
    : picker_(picker) {
}

uint32 OutlinerActorPickerSource::RootCount() const noexcept {
    return static_cast<uint32>(picker_.Candidates().Size());
}

uint64 OutlinerActorPickerSource::RootKey(uint32 index) const noexcept {
    return OutlinerActorPicker::KeyOfIndex(index);
}

Result<SharedPtr<ui::Element>> OutlinerActorPickerSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<OutlinerActorPickerRow>::TryMake(allocator, allocator, picker_);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> OutlinerActorPickerSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<OutlinerActorPickerRow>(row).Bind(item);
}

} // namespace rocks::editor
