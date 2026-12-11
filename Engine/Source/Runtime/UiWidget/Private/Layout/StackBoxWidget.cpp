#include <UiWidget/Layout/StackBoxWidgetSlot.generated.h>
#include <UiWidget/Layout/StackBoxWidget.h>
#include "../Core/MakeWidgetElement.h"
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

StackBoxWidget::StackBoxWidget(Allocator& allocator) noexcept : StackPanelWidget(allocator) {
}

TypeId StackBoxWidget::SlotType() const noexcept {
    return GeneratedType<StackBoxWidgetSlot>::Id();
}

Result<SharedPtr<Element>> StackBoxWidget::CreatePanel(Allocator& allocator) noexcept {
    return MakeWidgetElement<StackPanel>(allocator, IsVertical(orientation_)
                                                        ? StackDirection::Vertical
                                                        : StackDirection::Horizontal);
}

void StackBoxWidget::SetVertical(bool vertical) noexcept {
    orientation_ = ToWidgetOrientation(vertical);
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }
}

void StackBoxWidget::ApplyProperties(Element& element, PropertyApplyReport&) noexcept {
    StaticElementCast<StackPanel>(element).SetDirection(
        IsVertical(orientation_) ? StackDirection::Vertical : StackDirection::Horizontal);
}

} // namespace rocks::ui
