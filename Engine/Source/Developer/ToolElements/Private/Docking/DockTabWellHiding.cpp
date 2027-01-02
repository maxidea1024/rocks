#include <ToolElements/Docking/DockManager.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>

// 독 영역 탭 줄 숨김과 탭 문맥 메뉴다(Docs/Design/UiToolkit 33.20절 — UE SDockingTabStack
// CanHideTabWell·MakeContextMenu, SDockingArea의 숨김 단추, "Docking.UnhideTabwellButton").
namespace rocks::ui {

namespace {

constexpr LogCategory LogDockTabWell{"ToolElements.DockTabWell"};

// "Show Tabs" 단추 아이콘과 크기다(UE Icon8x8 "Starship/Docking/show-tab-well" — Rocks가 그린 SVG,
// 묶음 왼쪽 위를 채우는 직각 삼각형).
constexpr VectorImageKey UnhideTabWellIcon = VectorImageKey::FromPath("Docking/UnhideTabWell");
constexpr Vec2 UnhideTabWellIconSize{8.0f, 8.0f};

// 문맥 메뉴 묶음 제목·항목과 단추 툴팁이다(UE SDockingTabStack LOCTEXT TabOptionsHeading·
// HideTabWell·HideTabWellTooltip, SDockingArea "Show Tabs").
constexpr TextLiteral TabOptionsHeading =
    Loc("ToolElements.DockTab.Options", "Options", {.note = "Heading of the tab context menu."});
constexpr TextLiteral HideTabsText =
    Loc("ToolElements.DockTab.HideTabs", "Hide Tabs", {.note = "Tab context menu entry."});
constexpr TextLiteral HideTabsToolTip =
    Loc("ToolElements.DockTab.HideTabsToolTip", "Collapses the tabs headers to save room.");
constexpr TextLiteral ShowTabsText =
    Loc("ToolElements.DockTab.ShowTabs", "Show Tabs",
        {.note = "Tooltip of the small triangle that shows hidden tab headers again."});
// 사이드바 항목이다(UE SDockingTabStack MoveToSidebar, STabSidebar AutoHideTab·CloseTab).
constexpr TextLiteral DockToSidebarText = Loc(
    "ToolElements.DockTab.DockToSidebar", "Dock to Sidebar", {.note = "Tab context menu entry."});
constexpr TextLiteral DockToSidebarToolTip =
    Loc("ToolElements.DockTab.DockToSidebarToolTip",
        "Moves this tab to a sidebar drawer on the side of the window closest to the tab.\nThe tab "
        "can be opened from the drawer and will automatically close again when clicking off it.");
constexpr TextLiteral UndockFromSidebarText =
    Loc("ToolElements.DockTab.UndockFromSidebar", "Undock from Sidebar",
        {.note = "Context menu entry of a tab in the sidebar."});
constexpr TextLiteral UndockFromSidebarToolTip = Loc(
    "ToolElements.DockTab.UndockFromSidebarToolTip",
    "Moves this tab out of the sidebar and back to a full tab where it previously was before it "
    "was added to the sidebar.");
constexpr TextLiteral CloseSidebarTabText =
    Loc("ToolElements.DockTab.CloseSidebarTab", "Close Tab",
        {.note = "Context menu entry of a tab in the sidebar."});
constexpr TextLiteral CloseSidebarTabToolTip =
    Loc("ToolElements.DockTab.CloseSidebarTabToolTip",
        "Close this tab, removing it from the sidebar and its parent tab well.");

// 닫기 묶음이다(UE SDockingTabStack
// CloseTab·CloseTabsToTheLeft·CloseTabsToTheRight·CloseOtherTabs).
constexpr TextLiteral CloseThisTabText =
    Loc("ToolElements.DockTab.CloseThis", "Close", {.note = "Tab context menu entry."});
constexpr TextLiteral CloseThisTabToolTip =
    Loc("ToolElements.DockTab.CloseThisToolTip", "Close this tab.");
constexpr TextLiteral CloseLeftTabsText =
    Loc("ToolElements.DockTab.CloseLeft", "Close Tabs to the Left",
        {.note = "Tab context menu entry."});
constexpr TextLiteral CloseLeftTabsToolTip =
    Loc("ToolElements.DockTab.CloseLeftToolTip", "Closes all tabs to the left of the active tab.");
constexpr TextLiteral CloseRightTabsText =
    Loc("ToolElements.DockTab.CloseRight", "Close Tabs to the Right",
        {.note = "Tab context menu entry."});
constexpr TextLiteral CloseRightTabsToolTip = Loc(
    "ToolElements.DockTab.CloseRightToolTip", "Closes all tabs to the right of the active tab.");
constexpr TextLiteral CloseOtherTabsText = Loc(
    "ToolElements.DockTab.CloseOthers", "Close Other Tabs", {.note = "Tab context menu entry."});
constexpr TextLiteral CloseOtherTabsToolTip =
    Loc("ToolElements.DockTab.CloseOthersToolTip", "Closes all tabs except for the active tab.");

// 바탕 없이 아이콘만 Primary 계열 색으로 그리는 단추다(UE Docking.UnhideTabwellButton — 보통
// Primary, 올림 PrimaryHover, 눌림 PrimaryPress, 여백 0).
ButtonStyle MakeUnhideTabWellButtonStyle() noexcept {
    return ButtonStyle{StyleBrush::None(),
                       StyleBrush::None(),
                       StyleBrush::None(),
                       StyleBrush::None(),
                       {},
                       {},
                       ColorRef::FromTheme(ThemeSlot::Primary),
                       ColorRef::FromTheme(ThemeSlot::PrimaryHover),
                       ColorRef::FromTheme(ThemeSlot::PrimaryPress),
                       ColorRef::FromTheme(ThemeSlot::Primary)};
}

} // namespace

SlotHandle DockManager::TopLeftStack() const noexcept {
    return FirstStackIn(root_);
}

bool DockManager::CanHideStack(SlotHandle stack) const noexcept {
    const Node* node = nodes_.Find(stack);
    // 떠 있는 창의 왼쪽 위 묶음은 탭 줄이 창을 끄는 손잡이라 숨기지 않는다(UE CanHideTabWell).
    return node && node->kind == Kind::Stack && node->tabs.Size() == 1 &&
           !(floating_ && stack == TopLeftStack());
}

float DockManager::WellHeight(const Node& node) const noexcept {
    return node.hideTabWell ? 0.0f : TabHeight();
}

const DockManager::UnhideButton* DockManager::FindUnhideButton(SlotHandle stack) const noexcept {
    for (const UnhideButton& unhide : unhideButtons_) {
        if (unhide.stack == stack) {
            return &unhide;
        }
    }

    return nullptr;
}

bool DockManager::CanHideTabWell(StringView id) const noexcept {
    const usize index = FindTab(id);
    return index != MaxSize && tabs_[index].sidebar == DockSidebarSide::None &&
           CanHideStack(tabs_[index].stack);
}

bool DockManager::IsTabWellHidden(StringView id) const noexcept {
    const usize index = FindTab(id);
    const Node* node = index == MaxSize || tabs_[index].sidebar != DockSidebarSide::None
                           ? nullptr
                           : nodes_.Find(tabs_[index].stack);
    return node && node->hideTabWell;
}

const Element* DockManager::UnhideTabWellButton(StringView id) const noexcept {
    const usize index = FindTab(id);
    const UnhideButton* unhide = index == MaxSize || tabs_[index].stack.IsNull() ||
                                         tabs_[index].sidebar != DockSidebarSide::None
                                     ? nullptr
                                     : FindUnhideButton(tabs_[index].stack);
    return unhide ? unhide->button.Get() : nullptr;
}

void DockManager::SetFloatingWindow(bool floating) noexcept {
    if (floating_ == floating) {
        return;
    }

    floating_ = floating;
    RebuildChildren();
}

bool DockManager::IsFloatingWindow() const noexcept {
    return floating_;
}

Result<void> DockManager::SetHideTabWell(StringView id, bool hide) noexcept {
    const usize index = FindTab(id);
    if (index == MaxSize || tabs_[index].stack.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const SlotHandle stack = tabs_[index].stack;
    if (hide && !CanHideTabWell(id)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!hide) {
        // 저장하지 않는 탭이 빠져도 다시 숨기지 않는다.
        nodes_[stack].hidesWhenAlone = false;
    }

    if (nodes_[stack].hideTabWell == hide) {
        return Result<void>::Success();
    }

    // 단추를 먼저 지어 실패하면 아무것도 바꾸지 않는다.
    if (hide && !FindUnhideButton(stack)) {
        auto reserved = unhideButtons_.TryEnsureCapacity(unhideButtons_.Size() + 1);
        if (!reserved) {
            return reserved;
        }

        auto button = MakeUnhideButton(stack);
        if (!button) {
            return Result<void>::Failure(button.Error());
        }

        // 위에서 확보했으므로 실패하지 않는다.
        (void)unhideButtons_.TryPushBack({stack, Move(button.Value())});
    }

    nodes_[stack].hideTabWell = hide;
    RebuildChildren();
    return Result<void>::Success();
}

Result<SharedPtr<Element>> DockManager::MakeUnhideButton(SlotHandle stack) noexcept {
    auto icon = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!icon) {
        return Result<SharedPtr<Element>>::Failure(icon.Error());
    }

    auto button = SharedPtr<Button>::TryMake(allocator_, allocator_);
    if (!button) {
        return Result<SharedPtr<Element>>::Failure(button.Error());
    }

    icon.Value()->SetDesiredSize(UnhideTabWellIconSize);
    // 아이콘은 누름을 가로채지 않는다(누름은 단추가 받는다).
    icon.Value()->SetVisibility(Visibility::HitTestInvisible);
    auto result = icon.Value()->SetStyleBrush(
        StyleBrush::SvgForeground(UnhideTabWellIcon, UnhideTabWellIconSize));
    // 누름은 단추가 잡은 채(capture) 끝나므로 콜백 안에서 단추를 트리에서 빼도 단추는 산다.
    // 단추는 영역이 쥐므로 영역을 raw로 부른다.
    if (result) {
        result = button.Value()->Construct(
            {.content = icon.Value(),
             .horizontalAlignment = StackAlignment::Center,
             .verticalAlignment = StackAlignment::Center,
             .onClicked = Delegate<void()>::CreateLambda([this, stack]() noexcept {
                 Node* node = nodes_.Find(stack);
                 if (node && node->hideTabWell) {
                     node->hideTabWell = false;
                     RebuildChildren();
                 }
             }),
             .focusable = false});
    }

    if (result) {
        result = button.Value()->SetStyle(MakeUnhideTabWellButtonStyle());
    }

    // 툴팁 "Show Tabs"는 셰이퍼가 있는 영역만 단다(닫기 단추 툴팁과 같다).
    if (result && textShaper_) {
        result = SetTextToolTip(*button.Value(), allocator_, textShaper_, ShowTabsText);
    }

    if (result) {
        result = Element::TryAddChild(button.Value());
    }

    if (!result) {
        return Result<SharedPtr<Element>>::Failure(result.Error());
    }

    return Result<SharedPtr<Element>>::Success(button.Value());
}

void DockManager::SyncTabWellHiding() noexcept {
    // 탭이 더해졌거나(UE AddTabWidget) 떠 있는 창의 왼쪽 위가 된 묶음은 숨김을 끈다.
    const SlotHandle topLeft = floating_ ? TopLeftStack() : SlotHandle{};
    for (auto it = nodes_.begin(); it != nodes_.end(); ++it) {
        Node& node = *it;
        const bool canHide =
            node.kind == Kind::Stack && node.tabs.Size() == 1 && it.Handle() != topLeft;
        // 저장하지 않는 탭 때문에 켜 둔 탭 줄은 그 탭이 모두 빠지면 다시 숨긴다. 저장하는 탭이
        // 더해지거나 빠졌으면 잊는다.
        const bool isAlone =
            node.kind == Kind::Stack && it.Handle() != topLeft && PersistentCount(node) == 1;
        if (node.hideTabWell && !canHide) {
            node.hideTabWell = false;
            node.hidesWhenAlone = isAlone;
        } else if (node.hidesWhenAlone && canHide) {
            node.hideTabWell = isAlone;
            node.hidesWhenAlone = false;
        } else {
            node.hidesWhenAlone = node.hidesWhenAlone && isAlone;
        }
    }

    // 숨김이 풀렸거나 사라진 묶음의 단추를 뗀다.
    for (usize i = unhideButtons_.Size(); i-- > 0;) {
        const Node* node = nodes_.Find(unhideButtons_[i].stack);
        if (node && node->hideTabWell) {
            continue;
        }

        (void)Element::RemoveChild(*unhideButtons_[i].button);
        (void)unhideButtons_.TryRemoveAt(i);
    }

    // 배치 복원으로 숨긴 묶음에 단추를 단다. 짓지 못하면 탭 줄을 다시 보인다(단추 없이 숨기면
    // 되돌릴 길이 없다).
    for (auto it = nodes_.begin(); it != nodes_.end(); ++it) {
        Node& node = *it;
        if (!node.hideTabWell || FindUnhideButton(it.Handle())) {
            continue;
        }

        auto reserved = unhideButtons_.TryEnsureCapacity(unhideButtons_.Size() + 1);
        auto button = reserved ? MakeUnhideButton(it.Handle())
                               : Result<SharedPtr<Element>>::Failure(reserved.Error());
        if (!button) {
            Log::Error(LogDockTabWell,
                       "The Show Tabs button could not be made; the tab well stays visible: "
                       "{Error}",
                       ErrorCodeName(button.Error()));
            node.hideTabWell = false;
            continue;
        }

        (void)unhideButtons_.TryPushBack({it.Handle(), Move(button.Value())});
    }
}

usize DockManager::TabAtHeader(Vec2 local) const noexcept {
    for (const Node& node : nodes_) {
        if (node.kind != Kind::Stack || node.hideTabWell) {
            continue;
        }

        for (usize i : node.tabs) {
            const Box2<float>& box = tabs_[i].headerBounds;
            if (local.x >= box.min.x && local.x < box.max.x && local.y >= box.min.y &&
                local.y < box.max.y) {
                return i;
            }
        }
    }

    return MaxSize;
}

bool DockManager::IsTabContextMenuOpen() const noexcept {
    return contextMenuOpen_;
}

Result<void> DockManager::OpenTabContextMenu(StringView id, Vec2 local, uint32 user) noexcept {
    const usize index = FindTab(id);
    if (index == MaxSize || tabs_[index].stack.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!textShaper_ || !Application::Find(*this)) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!contextAnchor_) {
        // 보이지 않는 자리 anchor다(UiToolkit 26.9절). 생성기·통지는 영역을 raw로 부른다(소멸자가
        // DisconnectMenu로 끊는다).
        auto made = MenuAnchor::MakeContextAnchor(allocator_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        made.Value()->SetMenuFactory(
            MenuAnchor::MenuFactory::CreateRaw(this, &DockManager::MakeTabContextMenu));
        made.Value()->SetOnOpenChanged(
            Delegate<void(bool)>::CreateRaw(this, &DockManager::OnTabContextMenuOpenChanged));
        contextAnchor_ = Move(made.Value());
    }

    if (contextMenuOpen_) {
        contextAnchor_->Close();
    }

    auto assigned = contextTab_.TryAssign(id);
    if (!assigned) {
        return assigned;
    }

    if (contextAnchor_->Parent() != this) {
        auto added = Element::TryAddChild(contextAnchor_);
        if (!added) {
            return added;
        }
    }

    // 팝업 층이 anchor 배치를 읽으므로 열기 전에 원점에 둔다(지점은 OpenAt이 준다). anchor는 입력
    // 경로(활성 자식)에 있어야 메뉴가 열린 채 남는다.
    RebuildChildren();
    auto opened =
        contextAnchor_->ArrangeIfNeeded(GetGeometry().MakeChild({}, AffineTransform2D{}, {}, {}));
    if (opened) {
        contextMenuOpen_ = true;
        opened = contextAnchor_->OpenAt(local, user, FocusCause::Pointer);
    }

    if (!opened || !contextAnchor_->IsOpen()) {
        contextMenuOpen_ = false;
        (void)Element::RemoveChild(*contextAnchor_);
        RebuildChildren();
        // 열기가 성공했는데 닫혀 있으면 팝업 층이 메뉴를 받지 않은 것이다.
        return opened ? Result<void>::Failure(ErrorCode::NotFound) : Move(opened);
    }

    return Result<void>::Success();
}

Result<SharedPtr<Element>> DockManager::MakeTabContextMenu() noexcept {
    if (!contextAnchor_ || !textShaper_) {
        return Result<SharedPtr<Element>>::Failure(ErrorCode::NotReady);
    }

    auto context = MenuContext::ForElement(allocator_, *this, textShaper_, *contextAnchor_);
    if (!context) {
        return Result<SharedPtr<Element>>::Failure(context.Error());
    }

    if (SidebarSide(contextTab_.View()) != DockSidebarSide::None) {
        return MakeSidebarContextMenu(context.Value());
    }

    // 숨길 수 있는지는 열 때 정한다(메뉴가 열린 동안 배치는 바뀌지 않는다). Fixed 영역도 숨길 수
    // 있다 — 숨김은 배치 변경이 아니다.
    // 메이저 탭 줄은 숨기지 않는다(UE CanSetAsActiveTab).
    const bool canHide = look_ != DockTabLook::Major && CanHideTabWell(contextTab_.View());
    MenuBuilder menu(context.Value(), contextAnchor_.Get());
    menu.BeginSection(TabOptionsHeading);
    menu.AddEntry(
        HideTabsText,
        {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
             if (auto hidden = SetHideTabWell(contextTab_.View(), true); !hidden) {
                 Log::Warning(LogDockTabWell,
                              "The tab well of tab '{Tab}' could not be hidden: {Error}",
                              contextTab_.View(), ErrorCodeName(hidden.Error()));
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([canHide]() noexcept { return canHide; }),
         .toolTip = HideTabsToolTip});
    AddDockToSidebarEntry(menu);
    if (const usize index = FindTab(contextTab_.View()); index != MaxSize) {
        AddCloseEntries(menu, index);
    }

    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<Element>>::Success(panel.Value());
}

void DockManager::AddCloseEntries(MenuBuilder& menu, usize index) noexcept {
    menu.BeginSection();
    const bool closable = tabs_[index].closable;
    menu.AddEntry(CloseThisTabText, {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                                         RequestCloseTab(contextTab_.View());
                                     }),
                                     .canExecute = Delegate<bool()>::CreateLambda(
                                         [closable]() noexcept { return closable; }),
                                     .toolTip = CloseThisTabToolTip});
    const auto neighbors = [this, &menu, index](const TextLiteral& label, const TextLiteral& tip,
                                                bool before, bool after) noexcept {
        const bool any = CloseNeighbors(index, before, after, false);
        menu.AddEntry(
            label, {.execute = Delegate<void()>::CreateLambda([this, before, after]() noexcept {
                        if (const usize tab = FindTab(contextTab_.View()); tab != MaxSize) {
                            (void)CloseNeighbors(tab, before, after, true);
                        }
                    }),
                    .canExecute = Delegate<bool()>::CreateLambda([any]() noexcept { return any; }),
                    .toolTip = tip});
    };
    neighbors(CloseLeftTabsText, CloseLeftTabsToolTip, true, false);
    neighbors(CloseRightTabsText, CloseRightTabsToolTip, false, true);
    neighbors(CloseOtherTabsText, CloseOtherTabsToolTip, true, true);
}

bool DockManager::CloseNeighbors(usize index, bool before, bool after, bool request) noexcept {
    // 문서 탭과 메이저 탭끼리만 함께 닫는다(UE
    // CanCloseTabsInDirectionOfTab·CloseDocumentAndMajorTabs).
    const auto closesTogether = [this](usize tab) noexcept {
        return look_ == DockTabLook::Major || tabs_[tab].role == DockRole::Document;
    };
    const Node* node = nodes_.Find(tabs_[index].stack);
    if (node == nullptr || !closesTogether(index)) {
        return false;
    }

    bool found = false;
    bool passed = false;
    for (usize tab : node->tabs) {
        if (tab == index) {
            passed = true;
            continue;
        }

        if (!(passed ? after : before) || !tabs_[tab].closable || !closesTogether(tab)) {
            continue;
        }

        found = true;
        if (request) {
            // 다음 프레임에 닫으므로 도는 동안 목록이 바뀌지 않는다.
            RequestCloseTab(tabs_[tab].id.View());
        }
    }

    return found;
}

void DockManager::AddDockToSidebarEntry(MenuBuilder& menu) noexcept {
    const usize index = FindTab(contextTab_.View());
    if (index == MaxSize || tabMode_ == DockTabMode::Fixed ||
        tabs_[index].role == DockRole::Major) {
        return;
    }

    const bool canDock = CanDockToSidebar(contextTab_.View());
    menu.AddEntry(
        DockToSidebarText,
        {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
             if (auto docked = DockToSidebar(contextTab_.View()); !docked) {
                 Log::Warning(LogDockTabWell,
                              "Tab '{Tab}' could not be docked to the sidebar: {Error}",
                              contextTab_.View(), ErrorCodeName(docked.Error()));
             }
         }),
         .canExecute = Delegate<bool()>::CreateLambda([canDock]() noexcept { return canDock; }),
         .toolTip = DockToSidebarToolTip});
}

Result<SharedPtr<Element>>
DockManager::MakeSidebarContextMenu(const SharedPtr<MenuContext>& context) noexcept {
    const usize index = FindTab(contextTab_.View());
    MenuBuilder menu(context, contextAnchor_.Get());
    menu.BeginSection(TabOptionsHeading);
    menu.AddEntry(UndockFromSidebarText,
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                       if (auto undocked = UndockFromSidebar(contextTab_.View()); !undocked) {
                           Log::Warning(
                               LogDockTabWell,
                               "Tab '{Tab}' could not be undocked from the sidebar: {Error}",
                               contextTab_.View(), ErrorCodeName(undocked.Error()));
                       }
                   }),
                   .toolTip = UndockFromSidebarToolTip});
    if (index != MaxSize && tabs_[index].closable) {
        menu.BeginSection();
        menu.AddEntry(CloseSidebarTabText,
                      {.execute = Delegate<void()>::CreateLambda(
                           [this]() noexcept { RequestCloseTab(contextTab_.View()); }),
                       .toolTip = CloseSidebarTabToolTip});
    }

    auto panel = menu.MakePanel();
    if (!panel) {
        return Result<SharedPtr<Element>>::Failure(panel.Error());
    }

    return Result<SharedPtr<Element>>::Success(panel.Value());
}

void DockManager::OnTabContextMenuOpenChanged(bool open) noexcept {
    if (open) {
        return;
    }

    contextMenuOpen_ = false;
    // 자리 anchor는 열린 동안만 자식이다.
    if (contextAnchor_ && contextAnchor_->Parent() == this) {
        (void)Element::RemoveChild(*contextAnchor_);
        RebuildChildren();
    }
}

} // namespace rocks::ui
