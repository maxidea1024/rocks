#include "ExpandableHeaderButton.h"

namespace rocks::ui {

ExpandableHeaderButton::ExpandableHeaderButton(Allocator& allocator) noexcept : Button(allocator) {
}

void ExpandableHeaderButton::SetExpandedState(bool expanded) noexcept {
    expanded_ = expanded;
}

AccessibleState ExpandableHeaderButton::GetAccessibleState() const noexcept {
    AccessibleState state;
    state.expanded = expanded_;
    return state;
}

} // namespace rocks::ui
