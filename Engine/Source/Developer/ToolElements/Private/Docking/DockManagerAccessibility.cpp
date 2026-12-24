#include <ToolElements/Docking/DockManager.h>

namespace rocks::ui {

AccessibleRole DockManager::GetAccessibleRole() const noexcept {
    return AccessibleRole::TabList;
}

AccessibleState DockManager::GetAccessibleState() const noexcept {
    AccessibleState state;
    state.multiSelect = false;
    return state;
}

void DockManager::DescribeAccessibleChild(const Element& child,
                                          AccessibleItem& item) const noexcept {
    for (usize i = 0; i < tabs_.Size(); ++i) {
        const Tab& tab = tabs_[i];
        if (tab.header.Get() != &child || tab.stack.IsNull()) {
            continue;
        }

        const Node& node = nodes_[tab.stack];
        item.role = AccessibleRole::TabItem;
        item.actions.Add(AccessibleAction::Select);
        for (usize place = 0; place < node.tabs.Size(); ++place) {
            if (node.tabs[place] == i) {
                item.state.selected = place == node.selected;
                item.state.position = static_cast<uint32>(place) + 1;
                item.state.setSize = static_cast<uint32>(node.tabs.Size());
            }
        }

        return;
    }
}

bool DockManager::PerformAccessibleChildAction(Element& child, AccessibleAction action,
                                               const AccessibleArgument&) noexcept {
    if (action != AccessibleAction::Select) {
        return false;
    }

    for (const Tab& tab : tabs_) {
        if (tab.header.Get() == &child) {
            return static_cast<bool>(ActivateTab(tab.id.View()));
        }
    }

    return false;
}

} // namespace rocks::ui
