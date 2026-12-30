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

AccessibleActions ExpandableHeaderButton::GetAccessibleActions() const noexcept {
    AccessibleActions actions(AccessibleAction::Expand);
    actions.Add(AccessibleAction::Collapse);
    return actions;
}

bool ExpandableHeaderButton::PerformAccessibleAction(AccessibleAction action,
                                                     const AccessibleArgument& argument) noexcept {
    if (!GetAccessibleActions().Contains(action)) {
        return false;
    }

    if (expanded_ != (action == AccessibleAction::Expand)) {
        Activate(argument.user, FocusCause::Navigation);
    }

    return true;
}

} // namespace rocks::ui
