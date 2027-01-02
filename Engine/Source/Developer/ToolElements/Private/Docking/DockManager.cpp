#include <ToolElements/Docking/DockManager.h>
#include <Core/Diagnostics/Log.h>
#include <ToolElements/Docking/DockTabGroup.h>
#include <ToolElements/Drawers/DrawerOverlay.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>

#include "DockSidebarButton.h"
#include "DockTabHeader.h"
#include "DockTabLooks.h"

namespace rocks::ui {

namespace {

constexpr LogCategory LogDockManager{"ToolElements.DockManager"};

// 탭 tabCount개 영역의 활성 자식 상한이다: 탭마다 머리와 내용 하나(숨긴 묶음은 머리 대신 "Show
// Tabs" 단추 — 33.20절, 접은 탭은 사이드바 단추와 서랍 — RocksStrata 44.4.4절), 그리고 열린 탭
// 문맥 메뉴 anchor 하나다.
constexpr usize DockVisibleCapacity(usize tabCount) noexcept {
    return 2 * tabCount + 1;
}

} // namespace

} // namespace rocks::ui

namespace rocks::ui {

DockManager::Node::Node(Allocator& allocator) noexcept : tabs(allocator) {
}

DockManager::Tab::Tab(Allocator& allocator) noexcept
    : id(allocator), group(allocator), placeAnchor(allocator) {
}

DockManager::DockManager(Allocator& allocator, DockTabMode tabMode, DockTabLook look) noexcept
    : Element(allocator), allocator_(allocator), tabMode_(tabMode), look_(look),
      tabStyle_(DefaultStyleOfLook(look)), tabs_(allocator), nodes_(allocator), visible_(allocator),
      pendingCloses_(allocator), unhideButtons_(allocator), contextTab_(allocator) {
    SetClipToBounds(true);
}

Result<void> DockManager::TryAddChild(const SharedPtr<Element>&) noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

DockManager::~DockManager() noexcept {
    // 메뉴 생성기·통지가 영역을 raw로 부른다 — 영역보다 오래 사는 anchor에서 끊는다.
    if (contextAnchor_) {
        contextAnchor_->DisconnectMenu();
    }

    ReleasePreview();
}

void DockManager::CloseWindowTabs() noexcept {
    EndDrag();
    root_ = {};
    nodes_.Clear();
    for (usize i = 0; i < tabs_.Size(); ++i) {
        LeaveSidebar(i);
        tabs_[i].stack = {};
        tabs_[i].closedStack = {};
        DropViews(i);
    }

    RebuildChildren();
}

void DockManager::CloseTabsInPlace() noexcept {
    for (usize i = 0; i < tabs_.Size(); ++i) {
        if (!tabs_[i].stack.IsNull()) {
            CloseAt(i);
        }
    }
}

bool DockManager::KeepsPlace(StringView id) const noexcept {
    const usize index = FindTab(id);
    return index != MaxSize && !LocationOf(tabs_[index]).IsNull();
}

void DockManager::SetWindowHitTest(DockWindowHitTest&& callback) noexcept {
    EndDrag();
    windowHitTest_ = Move(callback);
}

void DockManager::SetTabGroup(DockTabGroup* group) noexcept {
    group_ = group;
}

Result<void> DockManager::InvokeTab(StringView id) noexcept {
    return group_ != nullptr ? group_->InvokeTab(id) : OpenTab(id);
}

Result<bool> DockManager::ShowInGroup(StringView id) noexcept {
    return group_ != nullptr ? group_->ShowTab(id) : ShowInPlace(id);
}

Result<bool> DockManager::ShowInPlace(StringView id) noexcept {
    if (FindTab(id) == MaxSize) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    const bool open = IsOpen(id);
    if (SidebarSide(id) != DockSidebarSide::None || (!open && !CanRestoreTab(id))) {
        return Result<bool>::Success(false);
    }

    const Result<void> shown = open ? ActivateTab(id) : OpenTab(id);
    return shown ? Result<bool>::Success(true) : Result<bool>::Failure(shown.Error());
}

bool DockManager::IsOpenInGroup(StringView id) const noexcept {
    return group_ != nullptr ? group_->IsTabOpen(id) : IsOpen(id);
}

bool DockManager::IsActiveInGroup(StringView id) const noexcept {
    return group_ != nullptr ? group_->IsTabActive(id) : IsActive(id);
}

Result<void> DockManager::CloseInGroup(StringView id) noexcept {
    if (group_ == nullptr) {
        return IsOpen(id) ? CloseTab(id) : Result<void>::Failure(ErrorCode::NotFound);
    }

    auto closed = group_->CloseTab(id);
    if (!closed) {
        return Result<void>::Failure(closed.Error());
    }

    return closed.Value() ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
}

bool DockManager::FlashInGroup(StringView id) noexcept {
    return group_ != nullptr ? group_->FlashTab(id) : FlashTab(id);
}

bool DockManager::RemoveChild(Element&) noexcept {
    return false;
}

usize DockManager::FindTab(StringView id) const noexcept {
    for (usize i = 0; i < tabs_.Size(); ++i) {
        if (tabs_[i].id.View() == id) {
            return i;
        }
    }

    return MaxSize;
}

void DockManager::SetTextShaper(SharedPtr<TextShaper> shaper) noexcept {
    textShaper_ = Move(shaper);
}

const SharedPtr<TextShaper>& DockManager::GetTextShaper() const noexcept {
    return textShaper_;
}

Result<void> DockManager::RegisterTab(const DockTab& tab) noexcept {
    if (spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!tab.header || !tab.content || tab.header.Get() == tab.content.Get() || tab.id.IsEmpty() ||
        tab.role > DockRole::Document || tab.header->Parent() || tab.content->Parent() ||
        !tab.id.ValidateUtf8()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindTab(tab.id) != MaxSize) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (tabs_.Size() >= MaxSize / 2) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    Tab record(allocator_);
    auto result = record.id.TryAssign(tab.id);
    if (!result) {
        return result;
    }

    result = visible_.TryEnsureCapacity(DockVisibleCapacity(tabs_.Size() + 1));
    if (!result) {
        return result;
    }

    result = tabs_.TryEnsureCapacity(tabs_.Size() + 1);
    if (!result) {
        return result;
    }

    record.closable = tab.closable;
    result = AttachViews(record, {tab.header, tab.content});
    if (!result) {
        return result;
    }

    record.role = tab.role;
    return tabs_.TryPushBack(Move(record));
}

Result<void> DockManager::AttachViews(Tab& tab, const DockTabViews& views) noexcept {
    if (!views.header || !views.content || views.header.Get() == views.content.Get() ||
        views.header->Parent() || views.content->Parent()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 패널이 자기 영역 밖에 그리더라도 이웃 탭의 헤더나 입력 영역을 덮지 않게 한다. 머리는 UE
    // SDockTab처럼 탭 여백·상태별 brush·전경색을 맡는 DockTabHeader로 감싼다(스스로 자른다).
    // 머리는 관리자의 탭 스타일을 처음 값으로 받고, 붙은 뒤에는 스스로 활성 앱 스타일을
    // 따른다(머리는 다른 관리자로 옮겨질 수 있다).
    auto header = SharedPtr<DockTabHeader>::TryMake(allocator_, allocator_, look_, tabStyle_);
    auto body = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    auto title = SharedPtr<SizeBox>::TryMake(allocator_, allocator_);
    if (!header) {
        return Result<void>::Failure(header.Error());
    }

    if (!body || !title) {
        return Result<void>::Failure(!body ? body.Error() : title.Error());
    }

    body.Value()->SetClipToBounds(true);
    title.Value()->SetClipToBounds(true);
    auto added = title.Value()->TryAddChild(views.header);
    if (added) {
        added = header.Value()->TryAddChild(title.Value());
    }

    if (!added) {
        return added;
    }

    if (tab.closable) {
        DockTabHeader* raw = header.Value().Get();
        added = raw->AddCloseButton(Delegate<void()>::CreateLambda([raw]() noexcept {
                                        auto* owner = ElementCast<DockManager>(raw->Parent());
                                        if (!owner) {
                                            return;
                                        }

                                        for (const Tab& candidate : owner->tabs_) {
                                            if (candidate.header.Get() == raw) {
                                                // 버튼 콜백 안에서 그 버튼을 지우지 않게 다음
                                                // 프레임에 닫는다(6.1절).
                                                owner->RequestCloseTab(candidate.id.View());
                                                return;
                                            }
                                        }
                                    }),
                                    textShaper_);
        if (!added) {
            return added;
        }
    }

    added = header.Value()->SetIconColor(tab.iconColor);
    if (added) {
        added = header.Value()->SetIcon(tab.icon);
    }

    if (added && tab.nameHidden) {
        added = header.Value()->SetNameHidden(true, tab.displayName);
    }

    // 툴팁은 탭 이름이다(UE SDockTab — 좁아져 이름이 잘려도 전체를 볼 수 있다).
    if (added && textShaper_ && tab.displayName.IsValid()) {
        added = SetTextToolTip(*header.Value(), allocator_, textShaper_, tab.displayName);
    }

    DockTabHeader* dragged = header.Value().Get();
    dragged->SetOnDragActivate(Delegate<void()>::CreateLambda([dragged]() noexcept {
        auto* owner = ElementCast<DockManager>(dragged->Parent());
        if (!owner) {
            return;
        }

        for (const Tab& candidate : owner->tabs_) {
            if (candidate.header.Get() == dragged) {
                (void)owner->ActivateTab(candidate.id.View());
                return;
            }
        }
    }));

    if (!added) {
        return added;
    }

    added = body.Value()->TryAddChild(views.content);
    if (!added) {
        return added;
    }

    added = Element::TryAddChild(header.Value());
    if (!added) {
        return added;
    }

    added = Element::TryAddChild(body.Value());
    if (!added) {
        (void)Element::RemoveChild(*header.Value());
        return added;
    }

    tab.header = header.Value();
    tab.content = body.Value();
    return Result<void>::Success();
}

Result<void> DockManager::RegisterSpawner(StringView id, const Text& displayName, StringView group,
                                          DockRole role, bool listed, bool closable,
                                          DockTabSpawner&& spawn) noexcept {
    if (spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (id.IsEmpty() || !id.ValidateUtf8() || !group.ValidateUtf8() || !spawn.IsBound() ||
        role > DockRole::Document) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (FindTab(id) != MaxSize) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (tabs_.Size() >= MaxSize / 2) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    Tab tab(allocator_);
    auto set = tab.id.TryAssign(id);
    if (!set) {
        return set;
    }

    tab.displayName = displayName.Clone();
    set = tab.group.TryAssign(group);
    if (!set) {
        return set;
    }

    set = visible_.TryEnsureCapacity(DockVisibleCapacity(tabs_.Size() + 1));
    if (!set) {
        return set;
    }

    set = tabs_.TryEnsureCapacity(tabs_.Size() + 1);
    if (!set) {
        return set;
    }

    tab.role = role;
    tab.listed = listed;
    tab.closable = closable;
    tab.lazy = true;
    tab.spawn = Move(spawn);
    return tabs_.TryPushBack(Move(tab));
}

Result<void> DockManager::SetTabIcon(StringView id, VectorImageKey icon) noexcept {
    const usize index = FindTab(id);
    if (index == MaxSize) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Tab& tab = tabs_[index];
    if (tab.header) {
        if (auto set = StaticElementCast<DockTabHeader>(*tab.header).SetIcon(icon); !set) {
            return set;
        }
    }

    if (tab.sidebarButton) {
        if (auto set = StaticElementCast<DockSidebarButton>(*tab.sidebarButton).SetIcon(icon);
            !set) {
            return set;
        }
    }

    tab.icon = icon;
    return Result<void>::Success();
}

Result<void> DockManager::SetTabIconColor(StringView id, Optional<LinearColor> color) noexcept {
    const usize index = FindTab(id);
    if (index == MaxSize) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Tab& tab = tabs_[index];
    if (tab.header) {
        if (auto set = StaticElementCast<DockTabHeader>(*tab.header).SetIconColor(color); !set) {
            return set;
        }
    }

    tab.iconColor = color;
    return Result<void>::Success();
}

Result<void> DockManager::SetTabNameHidden(StringView id, bool hidden) noexcept {
    const usize index = FindTab(id);
    if (index == MaxSize) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Tab& tab = tabs_[index];
    if (hidden && !tab.displayName.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (tab.nameHidden == hidden) {
        return Result<void>::Success();
    }

    if (tab.header) {
        if (auto set = StaticElementCast<DockTabHeader>(*tab.header)
                           .SetNameHidden(hidden, tab.displayName);
            !set) {
            return set;
        }
    }

    tab.nameHidden = hidden;
    return Result<void>::Success();
}

usize DockManager::RegisteredCount() const noexcept {
    return tabs_.Size();
}

Result<DockTabInfo> DockManager::TabInfo(usize index) const noexcept {
    if (index >= tabs_.Size()) {
        return Result<DockTabInfo>::Failure(ErrorCode::InvalidArgument);
    }

    const Tab& tab = tabs_[index];
    return Result<DockTabInfo>::Success(
        {tab.id.View(), tab.displayName.IsValid() ? &tab.displayName : nullptr, tab.group.View(),
         tab.role, tab.listed, !tab.stack.IsNull(), tab.persistent, tab.icon});
}

Optional<DockTabInfo> DockManager::FindTabInfo(StringView id) const noexcept {
    const usize index = FindTab(id);
    if (index == MaxSize) {
        return {};
    }

    auto info = TabInfo(index);
    return info ? Optional<DockTabInfo>(info.Value()) : Optional<DockTabInfo>();
}

const Text* DockManager::DisplayName(StringView id) const noexcept {
    const usize index = FindTab(id);
    if (index == MaxSize || !tabs_[index].displayName.IsValid()) {
        return nullptr;
    }

    return &tabs_[index].displayName;
}

Result<void> DockManager::EnsureViews(usize index) noexcept {
    Tab& tab = tabs_[index];
    if (tab.header) {
        return Result<void>::Success();
    }

    if (!tab.spawn.IsBound()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    spawning_ = true;
    auto result = tab.spawn.Execute(allocator_);
    spawning_ = false;
    if (!result) {
        return Result<void>::Failure(result.Error());
    }

    return AttachViews(tab, result.Value());
}

void DockManager::DropViews(usize index) noexcept {
    Tab& tab = tabs_[index];
    if (!tab.lazy || !tab.header) {
        return;
    }

    (void)Element::RemoveChild(*tab.header);
    (void)Element::RemoveChild(*tab.content);
    tab.header.Reset();
    tab.content.Reset();
}

bool DockManager::IsOpen(StringView id) const noexcept {
    const usize i = FindTab(id);
    return i != MaxSize && !tabs_[i].stack.IsNull();
}

bool DockManager::IsActive(StringView id) const noexcept {
    const usize i = FindTab(id);
    if (i == MaxSize) {
        return false;
    }

    if (tabs_[i].sidebar != DockSidebarSide::None) {
        return tabs_[i].sidebarOpen;
    }

    const Node* node = nodes_.Find(tabs_[i].stack);
    return node && node->tabs[node->selected] == i;
}

const Element* DockManager::TabHeader(StringView id) const noexcept {
    const usize i = FindTab(id);
    if (i == MaxSize || tabs_[i].stack.IsNull() || !tabs_[i].header) {
        return nullptr;
    }

    return tabs_[i].sidebar != DockSidebarSide::None ? tabs_[i].sidebarButton.Get()
                                                     : tabs_[i].header.Get();
}

bool DockManager::FlashTab(StringView id) noexcept {
    const usize i = FindTab(id);
    if (i == MaxSize || tabs_[i].stack.IsNull() || !tabs_[i].header) {
        return false;
    }

    if (tabs_[i].sidebar != DockSidebarSide::None) {
        OpenSidebarDrawer(i, SidebarOpening::Focused);
        return true;
    }

    StaticElementCast<DockTabHeader>(*tabs_[i].header).Flash();
    return true;
}

void DockManager::RebuildChildren() noexcept {
    SyncTabWellHiding();
    // 머리를 뒤로 보내면 입력 경로에 없는 초점을 놓는다. 경로를 비우기 전에 해야 다른 칸의 초점이
    // 남는다.
    for (const Node& node : nodes_) {
        for (usize k = 0; node.kind == Kind::Stack && k < node.tabs.Size(); ++k) {
            StaticElementCast<DockTabHeader>(*tabs_[node.tabs[k]].header)
                .SetForeground(k == node.selected);
        }
    }

    visible_.Clear();
    for (auto it = nodes_.begin(); it != nodes_.end(); ++it) {
        const Node& node = *it;
        if (node.kind != Kind::Stack || node.tabs.IsEmpty()) {
            continue;
        }

        // 숨긴 묶음의 머리는 노출하지 않는다(탭 끌기 시작 자리 없음 — UE와 같다).
        for (usize k = 0; !node.hideTabWell && k < node.tabs.Size(); ++k) {
            (void)visible_.TryPushBack(tabs_[node.tabs[k]].header);
        }

        (void)visible_.TryPushBack(tabs_[node.tabs[node.selected]].content);
        // "Show Tabs" 단추는 내용 위에 겹친다(내용 다음 자식).
        if (const UnhideButton* unhide = FindUnhideButton(it.Handle())) {
            (void)visible_.TryPushBack(unhide->button);
        }
    }

    // 사이드바 단추와 서랍은 독 내용 위에 겹친다.
    PushSidebarChildren();
    // 열린 문맥 메뉴의 anchor는 입력 경로에 있어야 메뉴가 열린 채 남는다.
    if (contextAnchor_ && contextAnchor_->Parent() == this) {
        (void)visible_.TryPushBack(contextAnchor_);
    }

    InvalidateLayout();
    // 탭 전환은 활성 자식만 바꾼다 — 끄는 동안 숨은 탭의 드롭 후보를 다시 판정하게 알린다(36.10절).
    NoteInputPathChanged();
    SummonPinnedSidebarTabs();
}

Span<const SharedPtr<Element>> DockManager::ActiveChildren() const noexcept {
    return visible_.View();
}

Result<void> DockManager::OpenTab(StringView id) noexcept {
    if (spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const usize i = FindTab(id);
    if (i == MaxSize) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!tabs_[i].stack.IsNull()) {
        return ActivateTab(id);
    }

    // 닫힌 자리를 되살린다(UE InvokeTab — 닫힌 묶음, 선언한 자리의 묶음, 기준 탭 옆 순서).
    if (const auto closed = tabs_[i].closedStack; !closed.IsNull()) {
        return ReopenTab(i, closed);
    }

    if (const auto sibling = FindPlaceSibling(i); !sibling.IsNull()) {
        return Place(i, sibling, DockSide::Center, MaxSize);
    }

    if (const auto anchor = FindPlaceAnchor(i); !anchor.IsNull()) {
        return Place(i, anchor, tabs_[i].placeSide, MaxSize, tabs_[i].placeShare);
    }

    if (tabs_[i].placeEdge) {
        return Place(i, root_, tabs_[i].placeSide, MaxSize, tabs_[i].placeShare);
    }

    return Place(i, FirstStackIn(root_), DockSide::Center, MaxSize);
}

Result<void> DockManager::ReopenTab(usize index, SlotHandle stack) noexcept {
    if (auto views = EnsureViews(index); !views) {
        return views;
    }

    if (auto reserved = nodes_[stack].tabs.TryEnsureCapacity(nodes_[stack].tabs.Size() + 1);
        !reserved) {
        DropViews(index);
        return reserved;
    }

    // 자기 순번을 그대로 쓰므로 다른 숨은 탭의 순번은 바뀌지 않는다.
    Tab& tab = tabs_[index];
    Node& node = nodes_[stack];
    const usize at = math::Min(WellPlace(index, stack), node.tabs.Size());
    tab.closedStack = {};
    tab.hiddenPlace = 0;
    tab.stack = stack;
    (void)node.tabs.TryInsert(index, at);
    node.selected = at;
    RebuildChildren();
    MakeTabCurrent(index);
    return Result<void>::Success();
}

Result<void> DockManager::SetClosedPlace(StringView id, StringView relativeTo, DockSide side,
                                         float share) noexcept {
    // 탭을 여는 동안에는 그 탭의 묶음을 트리에서 뺄 수 없다.
    if (spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const usize i = FindTab(id);
    if (i == MaxSize) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (relativeTo.IsEmpty() || relativeTo == id || side > DockSide::Bottom ||
        !math::IsFinite(share) || share < MinDockShare || share > MaxDockShare) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto assigned = tabs_[i].placeAnchor.TryAssign(relativeTo); !assigned) {
        return assigned;
    }

    tabs_[i].placeEdge = false;
    tabs_[i].placeSide = side;
    tabs_[i].placeShare = share;
    // 선언이 닫을 때의 자리를 대신한다.
    ForgetClosedStack(i);
    return Result<void>::Success();
}

Result<void> DockManager::SetClosedEdge(StringView id, DockSide side, float share) noexcept {
    if (spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const usize i = FindTab(id);
    if (i == MaxSize) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (side == DockSide::Center || side > DockSide::Bottom || !math::IsFinite(share) ||
        share < MinDockShare || share > MaxDockShare) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    tabs_[i].placeAnchor.Clear();
    tabs_[i].placeEdge = true;
    tabs_[i].placeSide = side;
    tabs_[i].placeShare = share;
    ForgetClosedStack(i);
    return Result<void>::Success();
}

SlotHandle DockManager::LocationOf(const Tab& tab) noexcept {
    return tab.stack.IsNull() ? tab.closedStack : tab.stack;
}

bool DockManager::HoldsClosedTab(SlotHandle stack) const noexcept {
    for (const Tab& tab : tabs_) {
        if (tab.closedStack == stack) {
            return true;
        }
    }

    return false;
}

void DockManager::ForgetClosedStack(usize index) noexcept {
    const SlotHandle stack = tabs_[index].closedStack;
    if (stack.IsNull()) {
        return;
    }

    const usize place = tabs_[index].hiddenPlace;
    tabs_[index].closedStack = {};
    tabs_[index].hiddenPlace = 0;
    ShiftHiddenPlaces(stack, place, false);
    CollapseEmpty(stack);
    InvalidateLayout();
}

bool DockManager::CanRestoreTab(StringView id) const noexcept {
    const usize i = FindTab(id);
    if (i == MaxSize || !tabs_[i].stack.IsNull()) {
        return false;
    }

    return tabs_[i].placeEdge || !tabs_[i].closedStack.IsNull() || !FindPlaceSibling(i).IsNull() ||
           !FindPlaceAnchor(i).IsNull();
}

SlotHandle DockManager::FindPlaceAnchor(usize index) const noexcept {
    const usize anchor =
        tabs_[index].placeAnchor.IsEmpty() ? MaxSize : FindTab(tabs_[index].placeAnchor.View());
    return anchor == MaxSize ? SlotHandle{} : LocationOf(tabs_[anchor]);
}

SlotHandle DockManager::FindPlaceSibling(usize index) const noexcept {
    const Tab& tab = tabs_[index];
    if (!tab.placeEdge && (tab.placeAnchor.IsEmpty() || tab.placeSide == DockSide::Center)) {
        return {};
    }

    for (usize other = 0; other < tabs_.Size(); ++other) {
        const Tab& candidate = tabs_[other];
        // 옮겨진 탭은 따라가지 않는다(UE는 닫힌 탭이 원래 묶음에 남는다 — 지금 트리로 본다).
        if (other != index && !LocationOf(candidate).IsNull() &&
            candidate.placeEdge == tab.placeEdge && candidate.placeSide == tab.placeSide &&
            candidate.placeAnchor.View() == tab.placeAnchor.View() &&
            (tab.placeEdge ? IsAtEdge(candidate) : IsAtPlace(candidate))) {
            return LocationOf(candidate);
        }
    }

    return {};
}

bool DockManager::IsAtPlace(const Tab& tab) const noexcept {
    const usize anchor = FindTab(tab.placeAnchor.View());
    if (anchor == MaxSize || LocationOf(tabs_[anchor]).IsNull() ||
        tab.placeSide == DockSide::Center) {
        return false;
    }

    // 탭 묶음에서 올라가며 다른 가지 안에 기준 탭 묶음이 든 첫 분할을 찾는다. 그 분할 방향과 탭
    // 쪽 가지 순서가 side와 맞으면 그 자리다(자리 안에서 더 나뉜 묶음도 든다).
    const bool horizontal = tab.placeSide == DockSide::Left || tab.placeSide == DockSide::Right;
    const bool first = tab.placeSide == DockSide::Left || tab.placeSide == DockSide::Top;
    for (auto branch = LocationOf(tab); !nodes_[branch].parent.IsNull();
         branch = nodes_[branch].parent) {
        const Node& split = nodes_[nodes_[branch].parent];
        const bool branchFirst = split.first == branch;
        const auto other = branchFirst ? split.second : split.first;
        bool holdsAnchor = false;
        for (auto node = LocationOf(tabs_[anchor]); !node.IsNull() && !holdsAnchor;
             node = nodes_[node].parent) {
            holdsAnchor = node == other;
        }

        if (holdsAnchor) {
            return split.kind == (horizontal ? Kind::Horizontal : Kind::Vertical) &&
                   branchFirst == first;
        }
    }

    return false;
}

bool DockManager::IsAtEdge(const Tab& tab) const noexcept {
    // 같은 방향으로 나눈 분할마다 side 쪽 가지여야 가장자리다. 다른 방향 분할(가장자리 기둥을
    // 위아래로 나눈 것)은 상관없다.
    const Kind kind = tab.placeSide == DockSide::Left || tab.placeSide == DockSide::Right
                          ? Kind::Horizontal
                          : Kind::Vertical;
    const bool first = tab.placeSide == DockSide::Left || tab.placeSide == DockSide::Top;
    bool isSplit = false;
    for (auto branch = LocationOf(tab); !nodes_[branch].parent.IsNull();
         branch = nodes_[branch].parent) {
        const Node& split = nodes_[nodes_[branch].parent];
        if (split.kind != kind) {
            continue;
        }

        if ((split.first == branch) != first) {
            return false;
        }

        isSplit = true;
    }

    return isSplit;
}

Result<void> DockManager::ActivateTab(StringView id) noexcept {
    if (spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const usize index = FindTab(id);
    if (index == MaxSize || tabs_[index].stack.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (tabs_[index].sidebar != DockSidebarSide::None) {
        OpenSidebarDrawer(index, SidebarOpening::Focused);
        return Result<void>::Success();
    }

    Node& node = nodes_[tabs_[index].stack];
    for (usize i = 0; i < node.tabs.Size(); ++i) {
        if (node.tabs[i] == index) {
            if (node.selected != i) {
                node.selected = i;
                RebuildChildren();
                // 앞으로 가져온 탭이 지금 쓰는 탭이다(UE RefreshParentContent).
                MakeTabCurrent(index);
            }

            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::WrongContext);
}

void DockManager::ReplaceNode(SlotHandle oldNode, SlotHandle replacement) noexcept {
    const auto parent = nodes_[oldNode].parent;
    if (parent.IsNull()) {
        root_ = replacement;
    } else if (nodes_[parent].first == oldNode) {
        nodes_[parent].first = replacement;
    } else {
        nodes_[parent].second = replacement;
    }

    if (!replacement.IsNull()) {
        nodes_[replacement].parent = parent;
    }
}

void DockManager::CollapseEmpty(SlotHandle stack) noexcept {
    // 접은 탭이나 닫힌 탭이 남은 묶음은 되돌아올 자리라 지우지 않는다(UE SidebarTab·ClosedTab).
    if (stack.IsNull() || !nodes_[stack].tabs.IsEmpty() ||
        FindSidebarTabOf(stack, MaxSize) != MaxSize || HoldsClosedTab(stack)) {
        return;
    }

    const auto parent = nodes_[stack].parent;
    if (parent.IsNull()) {
        root_ = {};
    } else {
        const auto sibling =
            nodes_[parent].first == stack ? nodes_[parent].second : nodes_[parent].first;
        ReplaceNode(parent, sibling);
        (void)nodes_.TryRemove(parent);
    }

    (void)nodes_.TryRemove(stack);
}

usize DockManager::DetachTab(usize index) noexcept {
    const auto stack = tabs_[index].stack;
    if (stack.IsNull()) {
        return 0;
    }

    usize place = tabs_[index].hiddenPlace;
    if (tabs_[index].sidebar != DockSidebarSide::None) {
        LeaveSidebar(index);
    } else {
        Node& node = nodes_[stack];
        usize at = 0;
        while (at < node.tabs.Size() && node.tabs[at] != index) {
            ++at;
        }

        place = StackPlace(stack, at);
        RemoveFromStack(node, index);
    }

    ShiftHiddenPlaces(stack, place, false);
    tabs_[index].stack = {};
    return place;
}

void DockManager::RemoveFromStack(Node& node, usize index) noexcept {
    for (usize i = 0; i < node.tabs.Size(); ++i) {
        if (node.tabs[i] != index) {
            continue;
        }

        (void)node.tabs.TryRemoveAt(i);
        if (node.selected > i || (node.selected && node.selected == node.tabs.Size())) {
            --node.selected;
        }

        return;
    }
}

void DockManager::RequestCloseTab(StringView id) noexcept {
    String name(allocator_);
    if (!name.TryAssign(id) || !pendingCloses_.TryPushBack(Move(name))) {
        Log::Warning(LogDockManager, "The close request for tab '{Tab}' could not be stored", id);
        return;
    }

    if (closeTimer_) {
        return;
    }

    Application* app = Application::Find(*this);
    SharedPtr<Element> self = !app       ? SharedPtr<Element>{}
                              : Parent() ? Parent()->FindChild(this)
                                         : app->GetRoot();
    if (!app || self.Get() != this) {
        // 트리에 붙지 않은 영역의 버튼은 눌릴 수 없다 — 계약 위반으로 알리고 닫지 않는다.
        Log::Error(LogDockManager, "A tab close was requested on a dock area outside a window");
        pendingCloses_.Clear();
        return;
    }

    auto timer =
        app->StartFrameTimer(self, Delegate<void(double)>::CreateLambda([this](double) noexcept {
                                 closeTimer_.Reset();
                                 FlushPendingCloses();
                             }));
    if (!timer) {
        Log::Warning(LogDockManager, "The tab close could not be scheduled: {Error}",
                     ErrorCodeName(timer.Error()));
        pendingCloses_.Clear();
        return;
    }

    closeTimer_ = Move(timer.Value());
}

void DockManager::FlushPendingCloses() noexcept {
    // 닫기가 다른 요청을 더할 수 있어 목록을 옮겨 둔다.
    Array<String> closing = Move(pendingCloses_);
    pendingCloses_ = Array<String>(allocator_);
    for (const String& id : closing) {
        if (auto closed = CloseTab(id.View()); !closed && closed.Error() != ErrorCode::NotFound) {
            Log::Warning(LogDockManager, "Tab '{Tab}' could not be closed: {Error}", id.View(),
                         ErrorCodeName(closed.Error()));
        }
    }
}

Result<void> DockManager::CloseTab(StringView id) noexcept {
    if (spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const usize i = FindTab(id);
    if (i == MaxSize || tabs_[i].stack.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!tabs_[i].closable) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    CloseAt(i);
    return Result<void>::Success();
}

void DockManager::CloseAt(usize i) noexcept {
    EndDrag();
    const auto stack = tabs_[i].stack;
    // 빈 묶음도 트리에 남아 자리를 지킨다(UE ETabState::ClosedTab — 자리를 차지하지는 않는다). 탭의
    // 순번도 남긴다.
    const usize place = DetachTab(i);
    ShiftHiddenPlaces(stack, place, true);
    tabs_[i].closedStack = stack;
    tabs_[i].hiddenPlace = place;
    RebuildChildren();
    DropViews(i);
    // 남은 앞 탭이 지금 쓰는 탭이 된다(UE RefreshParentContent).
    if (const Node* node = nodes_.Find(stack); node && !node->tabs.IsEmpty()) {
        MakeTabCurrent(node->tabs[node->selected]);
    }
}

Result<void> DockManager::Dock(StringView id, StringView relativeTo, DockSide side,
                               float share) noexcept {
    if (spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const usize i = FindTab(id);
    const usize other = FindTab(relativeTo);
    if (i == MaxSize || other == MaxSize || tabs_[other].stack.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return Place(i, tabs_[other].stack, side, MaxSize, share);
}

Result<void> DockManager::DockAtEdge(StringView id, DockSide side, float share) noexcept {
    if (spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (side == DockSide::Center) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize i = FindTab(id);
    if (i == MaxSize) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 이미 루트 혼자인 탭은 그대로다(Place가 같은 묶음 한 탭을 거른다).
    return Place(i, root_, side, MaxSize, share);
}

void DockManager::SetOnExternalDrop(Delegate<void(StringView, Vec2)>&& callback) noexcept {
    externalDrop_ = Move(callback);
}

Result<void> DockManager::TransferTabTo(StringView id, DockManager& destination,
                                        StringView relativeTo, DockSide side) noexcept {
    if (tabMode_ == DockTabMode::Fixed || destination.tabMode_ == DockTabMode::Fixed) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (spawning_ || destination.spawning_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (this == &destination || side > DockSide::Bottom) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize index = FindTab(id);
    if (index == MaxSize) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (destination.FindTab(id) != MaxSize) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    SlotHandle target = destination.FirstStackIn(destination.root_);
    if (!relativeTo.IsEmpty()) {
        const usize other = destination.FindTab(relativeTo);
        if (other == MaxSize || destination.tabs_[other].stack.IsNull()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        target = destination.tabs_[other].stack;
    }

    return Transfer(index, destination, target, side, MaxSize);
}

Result<void> DockManager::Transfer(usize index, DockManager& destination, SlotHandle target,
                                   DockSide side, usize insertion) noexcept {
    if (&allocator_ != &destination.allocator_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (destination.tabs_.Size() >= MaxSize / 2) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    auto prepared =
        destination.visible_.TryEnsureCapacity(DockVisibleCapacity(destination.tabs_.Size() + 1));
    if (!prepared) {
        return prepared;
    }

    prepared = destination.tabs_.TryEnsureCapacity(destination.tabs_.Size() + 1);
    if (!prepared) {
        return prepared;
    }

    // 접은 탭은 탭 줄로 되돌린 뒤 옮긴다(옮기지 못하면 되돌린 채 남는다).
    if (tabs_[index].sidebar != DockSidebarSide::None) {
        prepared = UndockFromSidebar(tabs_[index].id.View());
        if (!prepared) {
            return prepared;
        }
    }

    // 생성기는 호출하지 않는다. 대상 배치가 실패하면 원래 부모와 탭 순서를 그대로 복구한다.
    const auto header = tabs_[index].header;
    const auto content = tabs_[index].content;
    auto attached = Result<void>::Success();
    if (header) {
        (void)Element::RemoveChild(*header);
        (void)Element::RemoveChild(*content);
        attached = destination.Element::TryAddChild(header);
        if (attached) {
            attached = destination.Element::TryAddChild(content);
        }
    }

    if (attached) {
        Tab staged(destination.allocator_);
        staged.header = header;
        staged.content = content;
        // 자리를 만들며 탭 줄을 숨길지 정하므로 먼저 옮긴다(33.28절).
        staged.persistent = tabs_[index].persistent;
        const usize next = destination.tabs_.Size();
        (void)destination.tabs_.TryPushBack(Move(staged));
        if (!tabs_[index].stack.IsNull()) {
            attached = destination.Place(next, target, side, insertion);
        }

        if (attached) {
            const auto stack = destination.tabs_[next].stack;
            const auto oldStack = tabs_[index].stack;
            (void)DetachTab(index);
            CollapseEmpty(oldStack);
            // 닫힌 자리는 이 트리의 자리라 옮긴 쪽에서 뜻이 없다(33.19절).
            ForgetClosedStack(index);
            destination.tabs_[next] = Move(tabs_[index]);
            destination.tabs_[next].stack = stack;
            destination.tabs_[next].placeAnchor.Clear();
            destination.tabs_[next].placeEdge = false;
            destination.tabs_[next].placeSide = DockSide::Center;
            RemoveTabAt(index);
            if (header) {
                StaticElementCast<DockTabHeader>(*header).SetLook(destination.look_,
                                                                  destination.tabStyle_);
            }

            EndDrag();
            destination.EndDrag();
            RebuildChildren();
            return Result<void>::Success();
        }

        (void)destination.tabs_.TryRemoveAt(next);
    }

    (void)destination.Element::RemoveChild(*header);
    (void)destination.Element::RemoveChild(*content);
    (void)Element::TryAddChild(header);
    (void)Element::TryAddChild(content);
    return attached;
}

usize DockManager::SubtreeDepth(SlotHandle handle) const noexcept {
    const auto& node = nodes_[handle];
    if (node.kind == Kind::Stack) {
        return 1;
    }

    const usize first = SubtreeDepth(node.first);
    const usize second = SubtreeDepth(node.second);
    return 1 + (first > second ? first : second);
}

Result<void> DockManager::Place(usize index, SlotHandle target, DockSide side, usize insertion,
                                float share) noexcept {
    const auto source = tabs_[index].stack;
    if (side > DockSide::Bottom || !math::IsFinite(share) || share < MinDockShare ||
        share > MaxDockShare) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!target.IsNull() &&
        (!nodes_.Find(target) ||
         (nodes_[target].kind != Kind::Stack && (target != root_ || side == DockSide::Center)))) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (side != DockSide::Center && source == target && !target.IsNull() &&
        tabs_[index].sidebar == DockSidebarSide::None && nodes_[target].tabs.Size() == 1) {
        return Result<void>::Success();
    }

    SlotHandle destination = target;
    SlotHandle split{};
    if (target.IsNull() || side != DockSide::Center) {
        if (target.IsNull() && !root_.IsNull()) {
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        usize depth = 0;
        for (auto p = target; !p.IsNull(); p = nodes_[p].parent) {
            ++depth;
        }

        // 루트를 새 분할로 감싸면 그 아래의 모든 가지가 한 단계 깊어진다.
        if (depth >= MaxDockTreeDepth ||
            (target == root_ && !target.IsNull() && SubtreeDepth(target) >= MaxDockTreeDepth)) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        auto added = nodes_.TryEmplace(allocator_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        destination = added.Value();
    }

    auto& list = nodes_[destination].tabs;
    auto reserved = list.TryEnsureCapacity(list.Size() + 1);
    if (!reserved) {
        if (destination != target) {
            (void)nodes_.TryRemove(destination);
        }

        return reserved;
    }

    if (!target.IsNull() && destination != target) {
        auto added = nodes_.TryEmplace(allocator_);
        if (!added) {
            (void)nodes_.TryRemove(destination);
            return Result<void>::Failure(added.Error());
        }

        split = added.Value();
    }

    // 메모리 확보가 끝난 뒤 기존 트리를 바꾼다. 슬롯 재할당 전의 노드 참조는 사용하지 않는다.
    if (source == destination && insertion != MaxSize) {
        const auto& current = nodes_[source].tabs;
        for (usize i = 0; i < current.Size(); ++i) {
            if (current[i] == index && i < insertion) {
                --insertion;
                break;
            }
        }
    }

    auto views = EnsureViews(index);
    if (!views) {
        if (!split.IsNull()) {
            (void)nodes_.TryRemove(split);
        }

        if (destination != target) {
            (void)nodes_.TryRemove(destination);
        }

        return views;
    }

    (void)DetachTab(index);
    Node& dest = nodes_[destination];
    const usize at = insertion < dest.tabs.Size() ? insertion : dest.tabs.Size();
    ShiftHiddenPlaces(destination, StackPlace(destination, at), true);
    (void)dest.tabs.TryInsert(index, at);
    dest.selected = at;
    tabs_[index].stack = destination;

    if (target.IsNull()) {
        root_ = destination;
    } else if (!split.IsNull()) {
        ReplaceNode(target, split);
        Node& branch = nodes_[split];
        branch.kind =
            side == DockSide::Left || side == DockSide::Right ? Kind::Horizontal : Kind::Vertical;
        const bool before = side == DockSide::Left || side == DockSide::Top;
        branch.first = before ? destination : target;
        branch.second = before ? target : destination;
        branch.fraction = before ? share : 1.0f - share;
        nodes_[target].parent = split;
        dest.parent = split;
    }

    if (source != destination) {
        CollapseEmpty(source);
    }

    ForgetClosedStack(index);
    RebuildChildren();
    MakeTabCurrent(index);
    return Result<void>::Success();
}

} // namespace rocks::ui
