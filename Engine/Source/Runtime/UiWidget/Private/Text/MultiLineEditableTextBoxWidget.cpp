#include <UiWidget/Text/MultiLineEditableTextBoxWidget.h>

namespace rocks::ui {

MultiLineEditableTextBoxWidget::MultiLineEditableTextBoxWidget(Allocator& allocator) noexcept
    : MultiLineEditableTextWidget(allocator) {
    // 상자는 UE처럼 Inherit이다. 안쪽 글 영역은 상자 Element가 스스로 자른다(Docs/Design/UiToolkit
    // 46.2절 2항 자르기 표).
    InitDefaultClipping(WidgetClipping::Inherit);
}

bool MultiLineEditableTextBoxWidget::HasBox() const noexcept {
    return true;
}

} // namespace rocks::ui
