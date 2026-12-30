#include <UiWidget/Layout/HorizontalBoxWidgetSlot.generated.h>
#include "../Core/MakeWidgetElement.h"
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiWidget/Layout/HorizontalBoxWidget.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

HorizontalBoxWidget::HorizontalBoxWidget(Allocator& allocator) noexcept
    : StackPanelWidget(allocator) {
}

TypeId HorizontalBoxWidget::SlotType() const noexcept {
    return GeneratedType<HorizontalBoxWidgetSlot>::Id();
}

Result<SharedPtr<Element>> HorizontalBoxWidget::CreatePanel(Allocator& allocator) noexcept {
    return MakeWidgetElement<HorizontalStack>(allocator);
}

} // namespace rocks::ui
