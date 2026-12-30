#include <UiWidget/Window/WindowTitleBarAreaWidgetSlot.generated.h>
#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Window/WindowTitleBarAreaWidget.h>
#include <UiFramework/Window/WindowTitleBarArea.h>

namespace rocks::ui {

TypeId WindowTitleBarAreaWidget::SlotType() const noexcept {
    return GeneratedType<WindowTitleBarAreaWidgetSlot>::Id();
}

WindowTitleBarAreaWidget::WindowTitleBarAreaWidget(Allocator& allocator) noexcept
    : ContentWidget(allocator) {
}

Result<SharedPtr<Element>> WindowTitleBarAreaWidget::CreatePanel(Allocator& allocator) noexcept {
    return MakeWidgetElement<WindowTitleBarArea>(allocator);
}

void WindowTitleBarAreaWidget::ApplyProperties(Element& element, PropertyApplyReport&) noexcept {
    StaticElementCast<WindowTitleBarArea>(element).SetDoubleClickTogglesFullscreen(fullscreen_);
}

void WindowTitleBarAreaWidget::SetDoubleClickTogglesFullscreen(bool enabled) noexcept {
    fullscreen_ = enabled;
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }
}
} // namespace rocks::ui
