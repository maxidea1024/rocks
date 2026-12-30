#include "ComponentPickerRowSource.h"

#include "ComponentPicker.h"
#include "ComponentPickerRow.h"

namespace rocks::editor {

ComponentPickerRowSource::ComponentPickerRowSource(ComponentPicker& picker) noexcept
    : picker_(picker) {
}

uint32 ComponentPickerRowSource::RootCount() const noexcept {
    return static_cast<uint32>(picker_.Lines().Size());
}

uint64 ComponentPickerRowSource::RootKey(uint32 index) const noexcept {
    return ComponentPicker::KeyOfLine(index);
}

bool ComponentPickerRowSource::IsItemSelectable(ui::TableItem item) const noexcept {
    const usize line = ComponentPicker::LineOfKey(item.key);
    return line < picker_.Lines().Size() && !picker_.Lines()[line].heading;
}

Result<SharedPtr<ui::Element>> ComponentPickerRowSource::CreateRow(Allocator& allocator) noexcept {
    auto row = SharedPtr<ComponentPickerRow>::TryMake(allocator, allocator, picker_);
    if (!row) {
        return Result<SharedPtr<ui::Element>>::Failure(row.Error());
    }

    auto ready = row.Value()->Initialize();
    return ready ? Result<SharedPtr<ui::Element>>::Success(row.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(ready.Error());
}

Result<void> ComponentPickerRowSource::BindRow(ui::Element& row, ui::TableItem item) noexcept {
    return ui::StaticElementCast<ComponentPickerRow>(row).Bind(item);
}

} // namespace rocks::editor
