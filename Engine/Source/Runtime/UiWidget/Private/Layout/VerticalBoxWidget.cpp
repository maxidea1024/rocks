#include <UiWidget/Layout/VerticalBoxWidgetSlot.generated.h>
#include "../Core/MakeWidgetElement.h"
#include <UiFramework/Layout/VerticalStack.h>
#include <UiWidget/Layout/VerticalBoxWidget.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

VerticalBoxWidget::VerticalBoxWidget(Allocator& allocator) noexcept : StackPanelWidget(allocator) {
}

TypeId VerticalBoxWidget::SlotType() const noexcept {
    return GeneratedType<VerticalBoxWidgetSlot>::Id();
}

Result<SharedPtr<Element>> VerticalBoxWidget::CreatePanel(Allocator& allocator) noexcept {
    return MakeWidgetElement<VerticalStack>(allocator);
}

} // namespace rocks::ui
