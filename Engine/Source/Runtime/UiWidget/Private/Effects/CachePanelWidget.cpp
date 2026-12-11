#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Effects/CachePanelWidget.h>
#include <UiFramework/Effects/CachePanel.h>

namespace rocks::ui {

CachePanelWidget::CachePanelWidget(Allocator& allocator) noexcept : ContentWidget(allocator) {
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
}

Result<SharedPtr<Element>> CachePanelWidget::CreatePanel(Allocator& allocator) noexcept {
    return MakeWidgetElement<CachePanel>(allocator);
}

} // namespace rocks::ui
