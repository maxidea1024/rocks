#include "SegmentButton.h"

namespace rocks::ui {

SegmentButton::SegmentButton(Allocator& allocator, bool radio) noexcept
    : CheckBox(allocator), radio_(radio) {
    SetFocusable(false);
}

AccessibleRole SegmentButton::GetAccessibleRole() const noexcept {
    return radio_ ? AccessibleRole::RadioButton : AccessibleRole::CheckBox;
}

AccessibleState SegmentButton::GetAccessibleState() const noexcept {
    AccessibleState state = CheckBox::GetAccessibleState();
    if (radio_) {
        state.selected = GetState() == CheckState::Checked;
    }

    return state;
}

AccessibleActions SegmentButton::GetAccessibleActions() const noexcept {
    return radio_ ? AccessibleActions(AccessibleAction::Select) : CheckBox::GetAccessibleActions();
}

bool SegmentButton::PerformAccessibleAction(AccessibleAction action,
                                            const AccessibleArgument& argument) noexcept {
    if (radio_ && action == AccessibleAction::Select && GetState() == CheckState::Checked) {
        return true;
    }

    return CheckBox::PerformAccessibleAction(action, argument);
}

} // namespace rocks::ui
