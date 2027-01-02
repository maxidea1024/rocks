#include <ToolElements/Docking/DockManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <ToolElements/Drawers/DrawerOverlay.h>
#include <UiFramework/Popups/MenuAnchor.h>

#include "DockSidebarButton.h"
#include "DockTabHeader.h"

// 독 영역 좌우 사이드바다(Docs/Design/RocksStrata 44.4.4절 — UE STabSidebar·STabDrawer). 접은 탭은
// 자기 묶음에 남고(Tab::stack), 단추와 서랍은 영역의 직접 자식이다.
namespace rocks::ui {

namespace {

constexpr LogCategory LogDockSidebarTabs{"ToolElements.DockSidebar"};

// 첫 단추 위의 빈 높이다(UE SetOffset(35)의 35 + 4).
constexpr float SidebarTopOffset = 39.0f;
constexpr DockSidebarSide SidebarSides[] = {DockSidebarSide::Left, DockSidebarSide::Right};

} // namespace

bool DockManager::HasDocked(SlotHandle handle) const noexcept {
    const Node* node = nodes_.Find(handle);
    if (!node) {
        return false;
    }

    return node->kind == Kind::Stack ? !node->tabs.IsEmpty()
                                     : HasDocked(node->first) || HasDocked(node->second);
}

SlotHandle DockManager::FirstStackIn(SlotHandle handle) const noexcept {
    while (const Node* node = nodes_.Find(handle)) {
        if (node->kind == Kind::Stack) {
            return handle;
        }

        // 탭이 보이는 묶음이 먼저다. 어디에도 없으면 첫 묶음이다.
        handle = !HasDocked(node->first) && HasDocked(node->second) ? node->second : node->first;
    }

    return {};
}

Vec2 DockManager::HorizontalSpan(SlotHandle handle) const noexcept {
    Vec2 span{0.0f, 1.0f};
    const Node* node = nodes_.Find(handle);
    while (node != nullptr) {
        const Node* parent = nodes_.Find(node->parent);
        // 보이는 탭이 없는 가지는 자리를 차지하지 않는다(ArrangeNode).
        if (parent != nullptr && parent->kind == Kind::Horizontal && HasDocked(parent->first) &&
            HasDocked(parent->second)) {
            const bool first = nodes_.Find(parent->first) == node;
            const float start = first ? 0.0f : parent->fraction;
            const float share = first ? parent->fraction : 1.0f - parent->fraction;
            span = {start + span.x * share, start + span.y * share};
        }

        node = parent;
    }

    return span;
}

usize DockManager::FindSidebarTabOf(SlotHandle stack, usize except) const noexcept {
    for (usize i = 0; i < tabs_.Size(); ++i) {
        if (i != except && tabs_[i].stack == stack && tabs_[i].sidebar != DockSidebarSide::None) {
            return i;
        }
    }

    return MaxSize;
}

bool DockManager::IsHiddenIn(const Tab& tab, SlotHandle stack) noexcept {
    return tab.closedStack == stack || (tab.stack == stack && tab.sidebar != DockSidebarSide::None);
}

usize DockManager::WellPlace(usize index, SlotHandle stack) const noexcept {
    const usize place = tabs_[index].hiddenPlace;
    usize hidden = 0;
    for (usize i = 0; i < tabs_.Size(); ++i) {
        if (i != index && IsHiddenIn(tabs_[i], stack) && tabs_[i].hiddenPlace < place) {
            ++hidden;
        }
    }

    return place - math::Min(hidden, place);
}

usize DockManager::StackPlace(SlotHandle stack, usize at) const noexcept {
    // 접은 탭과 닫힌 탭을 순번 순으로 끼워 넣으며 센다. 한 번 도는 동안 하나 이상 지나가므로 탭
    // 수만큼이면 끝난다.
    usize place = at;
    for (usize pass = 0; pass < tabs_.Size(); ++pass) {
        usize before = 0;
        for (const Tab& tab : tabs_) {
            if (IsHiddenIn(tab, stack) && tab.hiddenPlace <= place) {
                ++before;
            }
        }

        if (at + before == place) {
            break;
        }

        place = at + before;
    }

    return place;
}

void DockManager::ShiftHiddenPlaces(SlotHandle stack, usize from, bool insert) noexcept {
    for (Tab& tab : tabs_) {
        if (!IsHiddenIn(tab, stack) || tab.hiddenPlace < from) {
            continue;
        }

        if (insert) {
            ++tab.hiddenPlace;
        } else if (tab.hiddenPlace > from) {
            --tab.hiddenPlace;
        }
    }
}

bool DockManager::CanDockToSidebar(StringView id) const noexcept {
    const usize index = FindTab(id);
    if (index == MaxSize || tabMode_ == DockTabMode::Fixed || !textShaper_) {
        return false;
    }

    const Tab& tab = tabs_[index];
    if (tab.stack.IsNull() || tab.sidebar != DockSidebarSide::None || tab.role == DockRole::Major) {
        return false;
    }

    usize open = 0;
    for (const Tab& other : tabs_) {
        open += other.stack.IsNull() ? 0 : 1;
    }

    return open > 1;
}

Result<void> DockManager::DockToSidebar(StringView id) noexcept {
    if (spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const usize index = FindTab(id);
    if (index == MaxSize || tabs_[index].stack.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (tabs_[index].sidebar != DockSidebarSide::None) {
        return Result<void>::Success();
    }

    if (!textShaper_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!CanDockToSidebar(id)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    EndDrag();
    const SlotHandle stack = tabs_[index].stack;
    Node& node = nodes_[stack];
    // 묶음이 영역 가운데보다 왼쪽에 있으면 왼쪽이다. 폭 비율은 지금 묶음의 폭이다(UE
    // TargetDrawerSizePct).
    const Vec2 span = HorizontalSpan(stack);
    const DockSidebarSide side =
        (span.x + span.y) * 0.5f < 0.5f ? DockSidebarSide::Left : DockSidebarSide::Right;
    const float fraction = span.y - span.x;
    usize at = 0;
    while (at < node.tabs.Size() && node.tabs[at] != index) {
        ++at;
    }

    const usize place = StackPlace(stack, at);
    if (auto entered = EnterSidebar(index, side, fraction); !entered) {
        RebuildChildren();
        return entered;
    }

    tabs_[index].hiddenPlace = place;
    RemoveFromStack(node, index);
    RebuildChildren();
    // 남은 앞 탭이 지금 쓰는 탭이 된다. 남은 탭이 없으면 비운다(UE
    // SDockingTabWell::RemoveAndDestroyTab).
    if (node.tabs.IsEmpty()) {
        DockTabHeader::ClearCurrent();
    } else {
        MakeTabCurrent(node.tabs[node.selected]);
    }

    return Result<void>::Success();
}

Result<void> DockManager::UndockFromSidebar(StringView id) noexcept {
    if (spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const usize index = FindTab(id);
    if (index == MaxSize || tabs_[index].sidebar == DockSidebarSide::None) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Node& node = nodes_[tabs_[index].stack];
    if (auto reserved = node.tabs.TryEnsureCapacity(node.tabs.Size() + 1); !reserved) {
        return reserved;
    }

    EndDrag();
    ReturnToStack(index);
    RebuildChildren();
    return Result<void>::Success();
}

void DockManager::ReturnToStack(usize index) noexcept {
    const SlotHandle stack = tabs_[index].stack;
    // 옛 순번에서 아직 접혀 있거나 닫힌 앞 탭을 뺀 자리다.
    const usize place = WellPlace(index, stack);
    LeaveSidebar(index);
    Node& node = nodes_[stack];
    const usize at = math::Min(place, node.tabs.Size());
    // 부른 쪽이 자리를 확보했다.
    (void)node.tabs.TryInsert(index, at);
    node.selected = at;
}

Result<void> DockManager::EnterSidebar(usize index, DockSidebarSide side, float fraction) noexcept {
    if (!textShaper_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const bool right = side == DockSidebarSide::Right;
    auto button = SharedPtr<DockSidebarButton>::TryMake(allocator_, allocator_, textShaper_, look_,
                                                        tabStyle_);
    auto drawer = SharedPtr<DrawerOverlay>::TryMake(
        allocator_, allocator_,
        DefaultSidebarDrawerStyle(right ? DrawerEdge::Right : DrawerEdge::Left));
    if (!button || !drawer) {
        return Result<void>::Failure(!button ? button.Error() : drawer.Error());
    }

    // 탭 배열은 늘거나 줄 수 있다 — 콜백은 단추·서랍으로 탭을 찾는다.
    const Element* pressed = button.Value().Get();
    const Element* body = drawer.Value().Get();
    auto ready = button.Value()->Initialize(
        {.rightSide = right,
         .text = tabs_[index].displayName.IsValid() ? tabs_[index].displayName.Clone()
                                                    : Text::FromValue(tabs_[index].id.View()),
         .icon = tabs_[index].icon,
         .onPressed = Delegate<void()>::CreateLambda(
             [this, pressed]() noexcept { OnSidebarButtonPressed(FindSidebarTab(pressed)); }),
         .onPinClicked = Delegate<void()>::CreateLambda([this, pressed]() noexcept {
             const usize tab = FindSidebarTab(pressed);
             if (tab != MaxSize) {
                 PinSidebarTab(tab, !tabs_[tab].sidebarPinned);
             }
         })});
    if (ready) {
        ready = Element::TryAddChild(button.Value());
    }

    if (!ready) {
        return ready;
    }

    ready = Element::TryAddChild(drawer.Value());
    if (ready) {
        const SharedPtr<Element> content = tabs_[index].content;
        (void)Element::RemoveChild(*content);
        ready = drawer.Value()->Initialize(content);
        if (!ready) {
            drawer.Value()->ReleaseContent();
            (void)Element::RemoveChild(*drawer.Value());
            // 방금 뗀 자리다.
            (void)Element::TryAddChild(content);
        }
    }

    if (!ready) {
        (void)Element::RemoveChild(*button.Value());
        return ready;
    }

    drawer.Value()->SetTargetFraction(fraction);
    drawer.Value()->SetOnDismissed(
        Delegate<void()>::CreateLambda([this]() noexcept { RebuildChildren(); }));
    drawer.Value()->SetOnDismissRequested(Delegate<bool()>::CreateLambda([this, body]() noexcept {
        const usize tab = FindSidebarTab(body);
        if (tab == MaxSize || tabs_[tab].sidebarPinned) {
            return false;
        }

        CloseSidebarDrawer(tab);
        RebuildChildren();
        return true;
    }));

    uint32 order = 0;
    for (const Tab& other : tabs_) {
        if (other.sidebar == side) {
            order = math::Max(order, other.sidebarOrder + 1);
        }
    }

    Tab& tab = tabs_[index];
    tab.sidebar = side;
    tab.sidebarOrder = order;
    tab.hiddenPlace = 0;
    tab.sidebarPinned = false;
    tab.sidebarOpen = false;
    tab.sidebarButton = button.Value();
    tab.drawer = drawer.Value();
    StaticElementCast<DockTabHeader>(*tab.header).SetSidebarButton(button.Value().Get());
    return Result<void>::Success();
}

void DockManager::LeaveSidebar(usize index) noexcept {
    Tab& tab = tabs_[index];
    if (tab.sidebar == DockSidebarSide::None) {
        return;
    }

    if (tab.sidebarOpen) {
        ReturnSidebarFocus(index);
    }

    StaticElementCast<DockTabHeader>(*tab.header).SetSidebarButton(nullptr);
    const SharedPtr<DrawerOverlay> drawer = Move(tab.drawer);
    const SharedPtr<Element> button = Move(tab.sidebarButton);
    tab.sidebar = DockSidebarSide::None;
    tab.sidebarOrder = 0;
    tab.hiddenPlace = 0;
    // 되돌리거나 닫으면 고정과 폭을 잊는다(UE STabSidebar::RemoveTab).
    tab.sidebarPinned = false;
    tab.sidebarOpen = false;
    drawer->SetOnDismissed({});
    drawer->SetOnDismissRequested({});
    drawer->SnapClosed();
    drawer->ReleaseContent();
    (void)Element::RemoveChild(*drawer);
    (void)Element::RemoveChild(*button);
    if (auto added = Element::TryAddChild(tab.content); !added) {
        Log::Error(LogDockSidebarTabs, "The content of tab '{Tab}' could not return: {Error}",
                   tab.id.View(), ErrorCodeName(added.Error()));
    }
}

usize DockManager::FindSidebarTab(const Element* part) const noexcept {
    for (usize i = 0; i < tabs_.Size(); ++i) {
        if (part != nullptr && (tabs_[i].sidebarButton.Get() == part ||
                                static_cast<const Element*>(tabs_[i].drawer.Get()) == part)) {
            return i;
        }
    }

    return MaxSize;
}

usize DockManager::OpenDrawerAt(Vec2 windowPoint) const noexcept {
    for (usize i = 0; i < tabs_.Size(); ++i) {
        // 서랍 요소는 독 내용 전체를 덮으므로 내용 자리로 본다.
        if (tabs_[i].sidebarOpen && tabs_[i].content->GetGeometry().Contains(windowPoint)) {
            return i;
        }
    }

    return MaxSize;
}

usize DockManager::SidebarTabAt(Vec2 windowPoint) const noexcept {
    for (usize i = 0; i < tabs_.Size(); ++i) {
        if (tabs_[i].sidebarButton && tabs_[i].sidebarButton->GetGeometry().Contains(windowPoint)) {
            return i;
        }
    }

    return MaxSize;
}

void DockManager::OnSidebarButtonPressed(usize index) noexcept {
    if (index == MaxSize) {
        return;
    }

    if (!tabs_[index].sidebarOpen) {
        OpenSidebarDrawer(index, SidebarOpening::Focused);
    } else if (!tabs_[index].sidebarPinned) {
        CloseSidebarDrawer(index);
        RebuildChildren();
    } else {
        // 고정 서랍은 닫지 않고 초점만 준다(UE TryToggleSidebarDrawer).
        OpenSidebarDrawer(index, SidebarOpening::Focused);
    }
}

void DockManager::OpenSidebarDrawer(usize index, SidebarOpening opening) noexcept {
    const DockSidebarSide side = tabs_[index].sidebar;
    if (!tabs_[index].sidebarOpen) {
        // 먼저 열린 것으로 둔다 — 앞 서랍을 닫는 동안 고정 서랍이 끼어들지 않는다.
        tabs_[index].sidebarOpen = true;
        for (usize i = 0; i < tabs_.Size(); ++i) {
            if (i != index && tabs_[i].sidebar == side && tabs_[i].sidebarOpen) {
                CloseSidebarDrawer(i);
            }
        }

        RebuildChildren();
        const SharedPtr<DrawerOverlay> drawer = tabs_[index].drawer;
        drawer->Open();
        if (opening == SidebarOpening::Instant) {
            drawer->FinishAnimation();
        }
    }

    // 고정 서랍이 스스로 다시 나올 때는 초점을 빼앗지 않는다.
    if (opening == SidebarOpening::Focused) {
        MakeTabCurrent(index);
        sidebarFocus_[SidebarIndex(side)].Take(*this, tabs_[index].drawer, tabs_[index].id.View());
    }
}

void DockManager::ReturnSidebarFocus(usize index) noexcept {
    const Tab& tab = tabs_[index];
    const usize at = SidebarIndex(tab.sidebar);
    DrawerFocus& closing = sidebarFocus_[at];
    // 반대쪽 서랍이 이 서랍 안에서 초점을 받아 갔으면, 돌아갈 요소도 함께 넘긴다.
    sidebarFocus_[1 - at].Inherit(*tab.drawer, closing);
    closing.Restore(*this, *tab.drawer, tab.id.View());
}

void DockManager::CloseSidebarDrawer(usize index) noexcept {
    Tab& tab = tabs_[index];
    if (!tab.sidebarOpen) {
        return;
    }

    tab.sidebarOpen = false;
    ReturnSidebarFocus(index);
    // 닫힘 알림이 배열을 바꾸지 않지만 서랍은 붙잡아 둔다.
    const SharedPtr<DrawerOverlay> drawer = tab.drawer;
    drawer->Dismiss();
    if (StaticElementCast<DockTabHeader>(*tab.header).IsCurrent()) {
        DockTabHeader::ClearCurrent();
    }
}

void DockManager::PinSidebarTab(usize index, bool pinned) noexcept {
    const DockSidebarSide side = tabs_[index].sidebar;
    // 한 쪽에 하나다(UE OnTabDrawerPinButtonToggled).
    for (Tab& tab : tabs_) {
        if (tab.sidebar == side) {
            tab.sidebarPinned = false;
        }
    }

    tabs_[index].sidebarPinned = pinned;
    if (pinned && !tabs_[index].sidebarOpen) {
        OpenSidebarDrawer(index, SidebarOpening::Focused);
        return;
    }

    RebuildChildren();
}

void DockManager::SummonPinnedSidebarTabs() noexcept {
    for (const DockSidebarSide side : SidebarSides) {
        usize pinned = MaxSize;
        bool open = false;
        for (usize i = 0; i < tabs_.Size(); ++i) {
            if (tabs_[i].sidebar == side) {
                open = open || tabs_[i].sidebarOpen;
                pinned = tabs_[i].sidebarPinned ? i : pinned;
            }
        }

        if (!open && pinned != MaxSize) {
            OpenSidebarDrawer(pinned, summonInstantly_ ? SidebarOpening::Instant
                                                       : SidebarOpening::Unfocused);
        }
    }
}

void DockManager::DismissSidebarDrawersOutside(Span<const SharedPtr<Element>> path) noexcept {
    bool closed = false;
    // 단추 메뉴는 영역에 직접 붙으므로 누름 경로에 단추가 없다.
    const usize menuTab = contextMenuOpen_ ? FindTab(contextTab_.View()) : MaxSize;
    for (usize i = 0; i < tabs_.Size(); ++i) {
        if (!tabs_[i].sidebarOpen || tabs_[i].sidebarPinned) {
            continue;
        }

        // 서랍(그 서랍에서 연 메뉴 포함)과 같은 쪽 단추, 그 단추의 메뉴 누름은 안이다.
        bool inside = false;
        for (const SharedPtr<Element>& element : path) {
            const usize part =
                element.Get() == contextAnchor_.Get() ? menuTab : FindSidebarTab(element.Get());
            inside = inside || (part != MaxSize && tabs_[part].sidebar == tabs_[i].sidebar);
        }

        if (!inside) {
            CloseSidebarDrawer(i);
            closed = true;
        }
    }

    if (closed) {
        RebuildChildren();
    }
}

void DockManager::PushSidebarChildren() noexcept {
    bool watch = false;
    bool sideOpen[2] = {};
    for (const Tab& tab : tabs_) {
        if (tab.sidebar != DockSidebarSide::None && tab.sidebarOpen) {
            sideOpen[SidebarIndex(tab.sidebar)] = true;
        }
    }

    for (const Tab& tab : tabs_) {
        if (tab.sidebar == DockSidebarSide::None) {
            continue;
        }

        if (tab.sidebarOpen || tab.drawer->IsAnimating()) {
            (void)visible_.TryPushBack(tab.drawer);
        }

        watch = watch || (tab.sidebarOpen && !tab.sidebarPinned);
        StaticElementCast<DockSidebarButton>(*tab.sidebarButton)
            .SetState(tab.sidebarOpen, tab.sidebarPinned, sideOpen[SidebarIndex(tab.sidebar)]);
    }

    // 단추는 서랍 뒤다(서랍 그림자가 단추를 덮지 않는다).
    for (const Tab& tab : tabs_) {
        if (tab.sidebar != DockSidebarSide::None) {
            (void)visible_.TryPushBack(tab.sidebarButton);
        }
    }

    if (watch) {
        sidebarPresses_.Start(*this, OutsidePressWatcher::Handler::CreateRaw(
                                         this, &DockManager::DismissSidebarDrawersOutside));
    } else {
        sidebarPresses_.Stop();
    }
}

float DockManager::SidebarSpan(DockSidebarSide side) const noexcept {
    for (const Tab& tab : tabs_) {
        if (tab.sidebar == side) {
            // 가로 탭의 최대 높이가 사이드바 폭이다(UE STabDrawerButton WidthOverride).
            return tabStyle_.maxTabSize.y;
        }
    }

    return 0.0f;
}

Result<void> DockManager::ArrangeSidebars() noexcept {
    const Vec2 size = GetGeometry().size;
    const auto childAt = [this](Vec2 at, Vec2 extent) noexcept {
        return GetGeometry().MakeChild(extent, {1, 0, 0, 1, at.x, at.y}, {}, {});
    };
    for (const DockSidebarSide side : SidebarSides) {
        usize count = 0;
        for (const Tab& tab : tabs_) {
            count += tab.sidebar == side ? 1 : 0;
        }

        if (count == 0) {
            continue;
        }

        // 길이는 탭 최대 폭이고, 모자라면 고르게 줄인다(UE FillHeight·MaxHeight).
        const float width = SidebarSpan(side);
        const float length = math::Clamp((size.y - SidebarTopOffset) / static_cast<float>(count),
                                         0.0f, tabStyle_.maxTabSize.x);
        const float x = side == DockSidebarSide::Left ? 0.0f : math::Max(0.0f, size.x - width);
        float y = SidebarTopOffset;
        // 순서 값이 작은 단추부터 놓는다(값은 겹치지 않는다 — 복원 문서가 겹치게 주면 등록 순).
        usize previous = MaxSize;
        for (usize placedCount = 0; placedCount < count; ++placedCount) {
            const usize next = NextSidebarTab(side, previous);
            auto placed =
                tabs_[next].sidebarButton->ArrangeIfNeeded(childAt({x, y}, {width, length}));
            if (!placed) {
                return placed;
            }

            y += length;
            previous = next;
        }
    }

    for (const Tab& tab : tabs_) {
        if (tab.sidebar != DockSidebarSide::None &&
            (tab.sidebarOpen || tab.drawer->IsAnimating())) {
            auto placed = tab.drawer->ArrangeIfNeeded(
                childAt(contentBounds_.min, contentBounds_.max - contentBounds_.min));
            if (!placed) {
                return placed;
            }
        }
    }

    return Result<void>::Success();
}

usize DockManager::NextSidebarTab(DockSidebarSide side, usize previous) const noexcept {
    const auto precedes = [this](usize a, usize b) noexcept {
        return tabs_[a].sidebarOrder != tabs_[b].sidebarOrder
                   ? tabs_[a].sidebarOrder < tabs_[b].sidebarOrder
                   : a < b;
    };
    usize next = MaxSize;
    for (usize i = 0; i < tabs_.Size(); ++i) {
        if (tabs_[i].sidebar == side && (previous == MaxSize || precedes(previous, i)) &&
            (next == MaxSize || precedes(i, next))) {
            next = i;
        }
    }

    return next;
}

void DockManager::HideSubtree(SlotHandle handle) noexcept {
    Node* node = nodes_.Find(handle);
    if (!node) {
        return;
    }

    node->bounds = {};
    node->handle = {};
    if (node->kind != Kind::Stack) {
        HideSubtree(node->first);
        HideSubtree(node->second);
    }
}

bool DockManager::IsOverSidebar(Vec2 windowPoint, Vec2 local) const noexcept {
    if (local.x < contentBounds_.min.x || local.x >= contentBounds_.max.x) {
        return true;
    }

    // 닫히는 중인 서랍도 아직 보인다.
    for (const Tab& tab : tabs_) {
        if (tab.sidebar != DockSidebarSide::None &&
            (tab.sidebarOpen || tab.drawer->IsAnimating()) &&
            tab.drawer->BodyGeometry().Contains(windowPoint)) {
            return true;
        }
    }

    return false;
}

void DockManager::RestoreSidebar(Span<const SavedSidebarTab> saved) noexcept {
    for (const SavedSidebarTab& entry : saved) {
        Tab& tab = tabs_[entry.tab];
        // 문서를 쓴 뒤 탭 종류나 영역 방식이 바뀌었을 수 있다.
        auto entered = tabMode_ == DockTabMode::Fixed || tab.role == DockRole::Major
                           ? Result<void>::Failure(ErrorCode::Unsupported)
                           : EnterSidebar(entry.tab, entry.side, entry.fraction);
        if (entered) {
            tab.sidebarOrder = entry.order;
            tab.hiddenPlace = entry.place;
            tab.sidebarPinned = entry.pinned;
            continue;
        }

        Log::Warning(LogDockSidebarTabs,
                     "Tab '{Tab}' could not return to the sidebar and stays in its tab well: "
                     "{Error}",
                     tab.id.View(), ErrorCodeName(entered.Error()));
        // 묶음을 만들 때 자리를 확보했다(RestoreStack).
        (void)nodes_[tab.stack].tabs.TryPushBack(entry.tab);
    }
}

usize DockManager::SidebarIndex(DockSidebarSide side) noexcept {
    return side == DockSidebarSide::Right ? 1 : 0;
}

DockSidebarSide DockManager::SidebarSide(StringView id) const noexcept {
    const usize index = FindTab(id);
    return index == MaxSize ? DockSidebarSide::None : tabs_[index].sidebar;
}

Result<void> DockManager::SetSidebarPinned(StringView id, bool pinned) noexcept {
    const usize index = FindTab(id);
    if (index == MaxSize || tabs_[index].sidebar == DockSidebarSide::None) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (tabs_[index].sidebarPinned != pinned) {
        PinSidebarTab(index, pinned);
    }

    return Result<void>::Success();
}

bool DockManager::IsSidebarPinned(StringView id) const noexcept {
    const usize index = FindTab(id);
    return index != MaxSize && tabs_[index].sidebarPinned;
}

bool DockManager::DismissSidebarTab(StringView id) noexcept {
    const usize index = FindTab(id);
    if (index == MaxSize || !tabs_[index].sidebarOpen || tabs_[index].sidebarPinned) {
        return false;
    }

    CloseSidebarDrawer(index);
    RebuildChildren();
    return true;
}

void DockManager::FinishSidebarAnimations() noexcept {
    for (usize i = 0; i < tabs_.Size(); ++i) {
        if (const SharedPtr<DrawerOverlay> drawer = tabs_[i].drawer) {
            drawer->FinishAnimation();
        }
    }
}

const Element* DockManager::SidebarPinButton(StringView id) const noexcept {
    const usize index = FindTab(id);
    return index == MaxSize || !tabs_[index].sidebarButton
               ? nullptr
               : StaticElementCast<DockSidebarButton>(*tabs_[index].sidebarButton).PinButton();
}

const DrawerOverlay* DockManager::SidebarDrawer(StringView id) const noexcept {
    const usize index = FindTab(id);
    return index == MaxSize ? nullptr : tabs_[index].drawer.Get();
}

} // namespace rocks::ui
