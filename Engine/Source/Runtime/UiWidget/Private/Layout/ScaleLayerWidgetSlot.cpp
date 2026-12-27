#include <UiWidget/Layout/ScaleLayerWidgetSlot.h>

namespace rocks::ui {

ScaleLayerWidgetSlot::ScaleLayerWidgetSlot() noexcept {
    // 상수라 실패하지 않는다.
    (void)SetLayout(
        SlotPlacement{.horizontal = StackAlignment::Center, .vertical = StackAlignment::Center});
}

} // namespace rocks::ui
