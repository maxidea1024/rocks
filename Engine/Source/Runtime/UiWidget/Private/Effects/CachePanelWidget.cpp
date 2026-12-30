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

void CachePanelWidget::SetCanCache(bool canCache) noexcept {
    canCache_ = canCache;
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }
}

bool CachePanelWidget::CanCache() const noexcept {
    return canCache_;
}

void CachePanelWidget::ApplyProperties(Element& element, PropertyApplyReport&) noexcept {
    StaticElementCast<CachePanel>(element).SetCanCache(canCache_);
}

} // namespace rocks::ui
