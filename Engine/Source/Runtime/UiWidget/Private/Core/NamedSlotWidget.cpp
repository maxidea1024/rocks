#include "MakeWidgetElement.h"
#include <UiWidget/Core/NamedSlotWidget.h>
#include <UiFramework/Layout/SizeBox.h>

namespace rocks::ui {

NamedSlotWidget::NamedSlotWidget(Allocator& allocator) noexcept : ContentWidget(allocator) {
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
}

Result<SharedPtr<Element>> NamedSlotWidget::CreatePanel(Allocator& allocator) noexcept {
    return MakeWidgetElement<SizeBox>(allocator);
}

} // namespace rocks::ui
