#include <ToolElements/Docking/DockManager.h>

#include <Core/Move.h>
#include <ToolElements/Docking/DockTabGroup.h>
#include <ToolElements/Drawers/DrawerOverlay.h>
#include <UiFramework/Popups/TextToolTip.h>

#include "DockSidebarButton.h"
#include "DockTabHeader.h"

// 실행 중에 등록을 바꾸고 없애는 일과, 배치에 저장하지 않는 탭이다(Docs/Design/UiToolkit 33.28절).
namespace rocks::ui {

Result<void> DockManager::SetTabPersistent(StringView id, bool persistent) noexcept {
    const usize index = FindTab(id);
    if (index == MaxSize) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    tabs_[index].persistent = persistent;
    return Result<void>::Success();
}

Result<void> DockManager::SetTabDisplayName(StringView id, const Text& displayName) noexcept {
    const usize index = FindTab(id);
    if (index == MaxSize) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Tab& tab = tabs_[index];
    Text name = displayName.Clone();
    if (tab.sidebarButton) {
        const Text shown = name.IsValid() ? name.Clone() : Text::FromValue(tab.id.View());
        if (auto set = StaticElementCast<DockSidebarButton>(*tab.sidebarButton).SetText(shown);
            !set) {
            return set;
        }
    }

    if (tab.header && tab.nameHidden) {
        // 이름을 숨긴 머리는 접근 이름으로 이름을 갖는다. 다시 숨기면 새 이름을 받는다.
        DockTabHeader& header = StaticElementCast<DockTabHeader>(*tab.header);
        auto set = header.SetNameHidden(false, name);
        if (set) {
            set = header.SetNameHidden(true, name);
        }

        if (!set) {
            return set;
        }
    }

    if (tab.header && textShaper_) {
        if (auto set = SetTextToolTip(*tab.header, allocator_, textShaper_, name); !set) {
            return set;
        }
    }

    tab.displayName = Move(name);
    return Result<void>::Success();
}

void DockManager::RemoveTabAt(usize index) noexcept {
    (void)tabs_.TryRemoveAt(index);
    for (Node& node : nodes_) {
        for (usize& tab : node.tabs) {
            if (tab > index) {
                --tab;
            }
        }
    }
}

Result<void> DockManager::UnregisterTab(StringView id) noexcept {
    if (spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const usize index = FindTab(id);
    if (index == MaxSize) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 묶음이 사라질 수 있으므로 이 영역의 끌기와, 이 영역 위에서 하는 다른 창의 끌기를 그만둔다.
    EndDrag();
    if (previewOwner_ != nullptr) {
        previewOwner_->EndDrag();
    }

    const SlotHandle stack = tabs_[index].stack;
    (void)DetachTab(index);
    CollapseEmpty(stack);
    ForgetClosedStack(index);

    // 내용은 다른 것이 바뀐 뒤에 놓는다. 소멸하면서 이 영역을 읽을 수 있다.
    const Tab removed = Move(tabs_[index]);
    RemoveTabAt(index);
    if (removed.header) {
        (void)Element::RemoveChild(*removed.header);
        (void)Element::RemoveChild(*removed.content);
    }

    RebuildChildren();
    return Result<void>::Success();
}

DockManager* DockManager::FindAreaInGroup(StringView id) noexcept {
    if (group_ != nullptr) {
        return group_->FindTabArea(id);
    }

    return FindTab(id) != MaxSize ? this : nullptr;
}

Result<void> DockManager::UnregisterInGroup(StringView id) noexcept {
    DockManager* const area = FindAreaInGroup(id);
    return area != nullptr ? area->UnregisterTab(id) : Result<void>::Failure(ErrorCode::NotFound);
}

usize DockManager::PersistentCount(const Node& node) const noexcept {
    usize count = 0;
    for (const usize tab : node.tabs) {
        count += tabs_[tab].persistent ? 1u : 0u;
    }

    return count;
}

bool DockManager::HasPersistentHidden(SlotHandle stack, bool folded) const noexcept {
    for (const Tab& tab : tabs_) {
        const bool isHere = folded ? tab.stack == stack && tab.sidebar != DockSidebarSide::None
                                   : tab.closedStack == stack;
        if (isHere && tab.persistent) {
            return true;
        }
    }

    return false;
}

bool DockManager::HasPersistent(SlotHandle handle) const noexcept {
    if (handle.IsNull()) {
        return false;
    }

    const Node& node = nodes_[handle];
    if (node.kind != Kind::Stack) {
        return HasPersistent(node.first) || HasPersistent(node.second);
    }

    return PersistentCount(node) > 0 || HasPersistentHidden(handle, true) ||
           HasPersistentHidden(handle, false);
}

usize DockManager::PersistentPlace(SlotHandle stack, usize place) const noexcept {
    usize skipped = 0;
    const Node& node = nodes_[stack];
    for (usize at = 0; at < node.tabs.Size(); ++at) {
        skipped += !tabs_[node.tabs[at]].persistent && StackPlace(stack, at) < place ? 1u : 0u;
    }

    for (const Tab& tab : tabs_) {
        skipped += !tab.persistent && IsHiddenIn(tab, stack) && tab.hiddenPlace < place ? 1u : 0u;
    }

    return place - skipped;
}

usize DockManager::ActivePersistent(const Node& node) const noexcept {
    // 앞에 있는 탭부터 앞쪽으로 찾고, 없으면 그 뒤에서 찾는다.
    for (usize at = node.tabs.IsEmpty() ? 0 : node.selected + 1; at-- > 0;) {
        if (tabs_[node.tabs[at]].persistent) {
            return node.tabs[at];
        }
    }

    for (const usize tab : node.tabs) {
        if (tabs_[tab].persistent) {
            return tab;
        }
    }

    return MaxSize;
}

} // namespace rocks::ui
