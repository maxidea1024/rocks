#include <UiWidget/Layout/OverlayWidgetSlot.h>

namespace rocks::ui {

OverlayWidgetSlot::OverlayWidgetSlot() noexcept {
    // 상수라 실패하지 않는다.
    (void)SetLayout(
        SlotPlacement{.horizontal = StackAlignment::Start, .vertical = StackAlignment::Start});
}

} // namespace rocks::ui
