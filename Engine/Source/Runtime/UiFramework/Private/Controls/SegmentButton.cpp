#include "SegmentButton.h"

namespace rocks::ui {

SegmentButton::SegmentButton(Allocator& allocator, bool radio) noexcept
    : CheckBox(allocator), radio_(radio) {
    SetFocusable(false);
}

AccessibleRole SegmentButton::GetAccessibleRole() const noexcept {
    return radio_ ? AccessibleRole::RadioButton : AccessibleRole::CheckBox;
}

} // namespace rocks::ui
