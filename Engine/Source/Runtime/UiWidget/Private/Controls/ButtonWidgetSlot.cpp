#include <UiWidget/Controls/ButtonWidgetSlot.h>

namespace rocks::ui {
namespace {

// UE UButtonSlot 생성자의 FMargin(4, 2)다.
constexpr Vec4 DefaultButtonContentPadding{4, 2, 4, 2};

} // namespace

ButtonWidgetSlot::ButtonWidgetSlot() noexcept {
    // 상수라 실패하지 않는다.
    (void)SetLayout(SlotPlacement{.padding = DefaultButtonContentPadding,
                                  .horizontal = StackAlignment::Center,
                                  .vertical = StackAlignment::Center});
}

} // namespace rocks::ui
