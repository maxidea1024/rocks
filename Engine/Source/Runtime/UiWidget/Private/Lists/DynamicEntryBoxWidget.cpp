#include <UiWidget/Lists/DynamicEntryBoxWidget.h>

namespace rocks::ui {

DynamicEntryBoxWidget::DynamicEntryBoxWidget(Allocator& allocator) noexcept
    : DynamicEntryBoxBaseWidget(allocator) {
}

Result<ObjectHandle> DynamicEntryBoxWidget::CreateEntry(ObjectRegistry& objects,
                                                        ClassRef<UserWidget> type) noexcept {
    return CreateEntryInternal(objects, type);
}

} // namespace rocks::ui
