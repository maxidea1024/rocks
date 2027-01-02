#include "../Effects/GlassBackground.h"

#include <Core/Diagnostics/Log.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MenuPanel.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogMenuPanel{"UiFramework.MenuPanel"};

} // namespace

MenuPanel::MenuPanel(Allocator& allocator, const SharedPtr<MenuContext>& context,
                     MenuAnchor* owner) noexcept
    : Element(allocator), context_(context), owner_(owner), rows_(allocator) {
    // 긴 메뉴는 패널 안에서 스크롤하므로 경계 밖 항목은 그리지도 누르지도 않는다.
    SetClipToBounds(true);
}

Result<void> MenuPanel::AddItem(const SharedPtr<Element>& item) noexcept {
    if (!item) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return TryAddChild(item);
}

Result<void> MenuPanel::AddRow(const SharedPtr<MenuRow>& row) noexcept {
    if (!row) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto reserved = rows_.TryEnsureCapacity(rows_.Size() + 1);
    if (reserved) {
        reserved = TryAddChild(row);
    }

    if (!reserved) {
        return reserved;
    }

    // 용량을 미리 잡았으므로 실패하지 않는다.
    (void)rows_.TryPushBack(row.Get());
    row->SetPanel(this);
    return Result<void>::Success();
}

MenuRow* MenuPanel::FindRow(const Element* element) const noexcept {
    for (MenuRow* row : rows_) {
        if (row == element) {
            return row;
        }
    }

    return nullptr;
}

bool MenuPanel::IsKeyboardNavigating() const noexcept {
    return keyboardNavigating_;
}

void MenuPanel::SetKeyboardNavigating(bool navigating) noexcept {
    if (keyboardNavigating_ == navigating) {
        return;
    }

    keyboardNavigating_ = navigating;
    RepaintRows();
}

void MenuPanel::RepaintRows() noexcept {
    for (MenuRow* row : rows_) {
        row->InvalidatePaint();
    }
}

void MenuPanel::OnPointerMoved() noexcept {
    SetKeyboardNavigating(false);
}

void MenuPanel::FocusPanel(uint32 user) noexcept {
    auto self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (self) {
        // 초점 콜백 중(Busy)이면 그대로 둔다 — 다음 이동이 다시 맞춘다.
        (void)context_->GetApplication().SetFocus(user, self, FocusCause::Pointer);
    }
}

void MenuPanel::JoinColumn(MenuPanel& holder, MenuPanel* previous) noexcept {
    isColumn_ = true;
    previousColumn_ = previous;
    if (previous != nullptr) {
        previous->nextColumn_ = this;
    }

    if (holder.firstColumn_ == nullptr) {
        holder.firstColumn_ = this;
    }
}

float MenuPanel::OutlineWidth() const noexcept {
    return isColumn_ ? 0.0f : context_->Style().outline.outlineWidth;
}

bool MenuPanel::IsRoot() const noexcept {
    return owner_ != nullptr && owner_ == context_->Root();
}

MenuAnchor* MenuPanel::Owner() const noexcept {
    return owner_;
}

MenuRow* MenuPanel::OpenSubMenu() const noexcept {
    return openSub_ && openSub_->IsOpen() ? openSub_ : nullptr;
}

void MenuPanel::SwitchSubMenu(MenuRow* next) noexcept {
    clobber_.Reset();
    if (openSub_ && openSub_ != next) {
        openSub_->Close();
    }

    openSub_ = next;
    if (next && !next->IsOpen()) {
        // 채우기 실패면 하위 메뉴 없이 항목에 머문다(항목은 그대로 강조된다).
        (void)next->Open();
    }
}

float MenuPanel::ScrollOffset() const noexcept {
    return scroll_;
}

float MenuPanel::MaxScrollOffset() const noexcept {
    return maxScroll_;
}

float MenuPanel::ContentTop() const noexcept {
    return OutlineWidth() + context_->Style().panelPadding.y;
}

float MenuPanel::ViewHeight() const noexcept {
    const float outline = OutlineWidth();
    const Vec4 pad = context_->Style().panelPadding;
    return math::Max(0.0f, GetGeometry().size.y - 2 * outline - pad.y - pad.w);
}

void MenuPanel::ScrollIntoView(usize index) noexcept {
    if (index >= ChildCount()) {
        return;
    }

    // 아직 배치 전이면(열자마자 End 등) 기억했다가 배치에서 맞춘다.
    if (!arranged_) {
        pendingScroll_ = index;
        return;
    }

    if (maxScroll_ <= 0) {
        return;
    }

    const float next = ScrollTarget(index);
    if (next != scroll_) {
        scroll_ = next;
        InvalidateArrangement();
    }
}

float MenuPanel::ScrollTarget(usize index) const noexcept {
    float top = 0;
    for (usize i = 0; i < index; ++i) {
        if (ChildAt(i)->GetVisibility() != Visibility::Collapsed) {
            top += ChildAt(i)->GetDesiredSize().y;
        }
    }

    const float bottom = top + ChildAt(index)->GetDesiredSize().y;
    const float view = ViewHeight();
    float next = scroll_;
    if (top < next) {
        next = top;
    } else if (bottom > next + view) {
        next = bottom - view;
    }

    return math::Clamp(next, 0.0f, maxScroll_);
}

PointerReply MenuPanel::OnPointerEvent(const PointerEvent& event) noexcept {
    if (event.type == PointerEventType::Wheel && maxScroll_ > 0 && math::IsFinite(event.wheel)) {
        const float next =
            math::Clamp(scroll_ - event.wheel * MenuWheelScrollStep, 0.0f, maxScroll_);
        if (next != scroll_) {
            scroll_ = next;
            // 부모 항목이 밀려 가려지므로 열린 하위 메뉴를 닫는다.
            SwitchSubMenu(nullptr);
            InvalidateArrangement();
        }

        return {.handled = true};
    }

    if (event.type == PointerEventType::Move) {
        OnPointerMoved();
    }

    return Element::OnPointerEvent(event);
}

MenuRow* MenuPanel::HoveredRow() const noexcept {
    return hoveredRow_;
}

bool MenuPanel::SupportsKeyboardFocus() const noexcept {
    return true;
}

bool MenuPanel::FocusFirstItem(uint32 user) noexcept {
    Application& app = context_->GetApplication();
    for (usize i = 0; i < ChildCount(); ++i) {
        Element* item = ChildAt(i);
        if (FindRow(item) && item->IsEnabled()) {
            ScrollIntoView(i);
            SetKeyboardNavigating(true);
            return static_cast<bool>(app.SetFocus(user, ChildRefAt(i), FocusCause::Navigation));
        }
    }

    if (firstColumn_ != nullptr) {
        return firstColumn_->FocusFirstItem(user);
    }

    // 항목이 없는 메뉴(찾기 칸과 목록만 있는 고르개)는 위젯 줄의 첫 초점 요소다.
    for (usize i = 0; i < ChildCount(); ++i) {
        const auto moved =
            app.MoveFocusWithin(user, ChildRefAt(i), true, false, FocusCause::Navigation);
        if (!moved) {
            Log::Warning(LogMenuPanel, "The focus could not move into a menu row: {Error}",
                         ErrorCodeName(moved.Error()));
            continue;
        }

        if (moved.Value()) {
            ScrollIntoView(i);
            return true;
        }
    }

    return false;
}

bool MenuPanel::IsPointerInside() const noexcept {
    // 진입·이탈을 세지 않고 hover 경로를 묻는다 — 통지 중 경로가 바뀌어 이탈 통지가 끊겨도 계수가
    // 남지 않는다(리뷰 2026-11-27).
    return context_->GetApplication().IsHoveredByAnyUser(*this);
}

void MenuPanel::OnMouseEnter(uint32 user) noexcept {
    Element::OnMouseEnter(user);
    if (openSub_) {
        openSub_->InvalidatePaint();
    }
}

void MenuPanel::OnMouseLeave(uint32 user) noexcept {
    Element::OnMouseLeave(user);
    if (openSub_) {
        openSub_->InvalidatePaint();
    }
}

void MenuPanel::OnRowUnhovered(MenuRow& row) noexcept {
    if (hoveredRow_ != &row) {
        return;
    }

    hoveredRow_ = nullptr;
    clobber_.Reset();
    if (openSub_) {
        openSub_->InvalidatePaint();
    }
}

void MenuPanel::OnRowHovered(MenuRow& row) noexcept {
    hoveredRow_ = &row;
    MenuRow* open = OpenSubMenu();
    if (open) {
        // 열린 항목의 강조는 다른 항목을 hover하는 동안 꺼진다.
        open->InvalidatePaint();
    }

    if (open == &row) {
        // 열린 하위 메뉴 항목으로 돌아오면 바꾸기를 취소한다.
        clobber_.Reset();
        return;
    }

    if (!open) {
        // 열린 하위 메뉴가 없으면 바로 연다(UE SubMenuOpenTime 0).
        if (row.HasSubMenu()) {
            SwitchSubMenu(&row);
        }

        return;
    }

    // 다른 하위 메뉴가 열려 있으면 잠시 뒤 바꾼다(포인터가 하위 메뉴로 가는 중일 수 있다).
    ScheduleSubMenuSwitch(row.HasSubMenu() ? &row : nullptr);
}

void MenuPanel::OnWidgetHovered() noexcept {
    OnPointerMoved();
    MenuRow* open = OpenSubMenu();
    if (!open) {
        return;
    }

    // 열린 항목의 강조는 다른 칸을 hover하는 동안 꺼진다.
    open->InvalidatePaint();
    ScheduleSubMenuSwitch(nullptr);
}

void MenuPanel::OnWidgetUnhovered() noexcept {
    clobber_.Reset();
    if (openSub_) {
        openSub_->InvalidatePaint();
    }
}

void MenuPanel::ScheduleSubMenuSwitch(MenuRow* target) noexcept {
    auto self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    if (!self) {
        return;
    }

    auto timer = context_->GetApplication().StartTimer(
        self, SubMenuClobberDelay,
        Delegate<void()>::CreateLambda([this, target]() noexcept { SwitchSubMenu(target); }));
    clobber_ = timer ? Move(timer.Value()) : SharedPtr<UiTimer>{};
}

bool MenuPanel::MoveFocus(uint32 user, int32 step, bool toEnd) noexcept {
    // 사용 가능한 항목 사이를 돈다(끝에서 처음으로).
    const usize count = ChildCount();
    if (count == 0) {
        return false;
    }

    Application& app = context_->GetApplication();
    const auto focus = app.GetFocus(user);
    usize current = count;
    for (usize i = 0; i < count; ++i) {
        if (ChildAt(i) == focus.Get()) {
            current = i;
            break;
        }
    }

    for (usize tried = 0; tried < count; ++tried) {
        usize index = 0;
        if (toEnd) {
            index = step > 0 ? count - 1 - tried : tried;
        } else if (current == count) {
            index = step > 0 ? tried : count - 1 - tried;
        } else {
            const usize offset = (tried + 1) % count;
            index = step > 0 ? (current + offset) % count : (current + count - offset) % count;
        }

        Element* candidate = ChildAt(index);
        if (FindRow(candidate) && candidate->IsEnabled()) {
            // 키보드로 다른 항목으로 가면 열린 하위 메뉴를 닫는다(Windows 메뉴).
            if (openSub_ && openSub_ != candidate) {
                SwitchSubMenu(nullptr);
            }

            ScrollIntoView(index);
            SetKeyboardNavigating(true);
            return static_cast<bool>(app.SetFocus(user, ChildRefAt(index), FocusCause::Navigation));
        }
    }

    return false;
}

bool MenuPanel::JumpToLetter(uint32 user, char letter) noexcept {
    const usize count = ChildCount();
    const auto focus = context_->GetApplication().GetFocus(user);
    usize current = count;
    for (usize i = 0; i < count; ++i) {
        if (ChildAt(i) == focus.Get()) {
            current = i;
            break;
        }
    }

    // 항목 첫 글자(ASCII, 대소문자 무시)가 맞는 사용 가능 항목이다.
    const auto matches = [this, letter](const Element& item) noexcept {
        const MenuRow* row = FindRow(&item);
        if (!row || !item.IsEnabled()) {
            return false;
        }

        const StringView label = row->LabelText();
        if (label.IsEmpty()) {
            return false;
        }

        char first = label.Data()[0];
        if (first >= 'a' && first <= 'z') {
            first = static_cast<char>(first - 'a' + 'A');
        }

        return first == letter;
    };
    usize found = count;
    usize total = 0;
    for (usize step = 1; step <= count; ++step) {
        const usize index = current == count ? step - 1 : (current + step) % count;
        if (!matches(*ChildAt(index))) {
            continue;
        }

        if (found == count) {
            found = index;
        }

        ++total;
    }

    if (found == count) {
        return false;
    }

    ScrollIntoView(found);
    SetKeyboardNavigating(true);
    auto focused =
        context_->GetApplication().SetFocus(user, ChildRefAt(found), FocusCause::Navigation);
    if (focused && total == 1) {
        FindRow(ChildAt(found))->Invoke();
    }

    return true;
}

KeyReply MenuPanel::OnKeyEvent(const KeyEvent& key) noexcept {
    const uint32 user = key.user;
    const input::InputEvent& event = key.input;
    // 글자 점프는 입력 문자 기준이다(물리 키가 아니라 — AZERTY·Dvorak에서도 그 글자). Ctrl·Alt
    // 조합은 단축키·막대 가속키로 남긴다.
    if (event.type == input::InputEventType::Text) {
        Application& app = context_->GetApplication();
        uint32 code = event.codePoint;
        if (code >= 'a' && code <= 'z') {
            code = code - 'a' + 'A';
        }

        if (code >= 'A' && code <= 'Z' && !app.IsControlDown(user) && !app.IsAltDown(user)) {
            return KeyReply::FromHandled(JumpToLetter(user, static_cast<char>(code)));
        }

        return Element::OnKeyEvent(key);
    }

    // 방향키·Tab은 초점 항목에서 navigation으로 바뀌어 OnNavigation으로 온다(20.7절).
    if (event.type == input::InputEventType::KeyDown &&
        (event.key == input::Key::Home || event.key == input::Key::End)) {
        return KeyReply::FromHandled(MoveFocus(user, event.key == input::Key::Home ? -1 : 1, true));
    }

    return Element::OnKeyEvent(key);
}

NavigationBoundary MenuPanel::OnNavigation(uint32 user, FocusDirection direction) noexcept {
    bool handled = false;
    switch (direction) {
    case FocusDirection::Up:
    case FocusDirection::Previous:
        // 메뉴 안 Tab·Shift+Tab은 아래·위와 같다(초점이 메뉴 밖으로 빠지지 않는다).
        handled = MoveFocus(user, -1, false);
        break;
    case FocusDirection::Down:
    case FocusDirection::Next:
        handled = MoveFocus(user, 1, false);
        break;
    case FocusDirection::Left:
        if (previousColumn_ != nullptr) {
            handled = previousColumn_->FocusFirstItem(user);
            break;
        }

        // 하위 메뉴면 닫고 그 항목으로(항목이 초점을 되찾는다), 루트면 막대의 이전 메뉴로 간다.
        if (!IsRoot() && owner_) {
            owner_->Close();
            handled = true;
        } else {
            handled = context_->NavigateRoot(-1);
        }
        break;
    case FocusDirection::Right:
        if (nextColumn_ != nullptr) {
            handled = nextColumn_->FocusFirstItem(user);
            break;
        }

        // 하위 메뉴 항목은 키로 자기가 처리한다. 여기 오면(하위 메뉴 안의 일반 항목 포함) 막대의
        // 다음 메뉴로 간다(Windows).
        handled = context_->NavigateRoot(1);
        break;
    }

    return handled ? NavigationBoundary::Handled() : Element::OnNavigation(user, direction);
}

Vec2 MenuPanel::ComputeDesiredSize(float) const noexcept {
    Vec2 size{};
    for (usize i = 0; i < ChildCount(); ++i) {
        const Element* item = ChildAt(i);
        if (item->GetVisibility() == Visibility::Collapsed) {
            continue;
        }

        const Vec2 desired = item->GetDesiredSize();
        size.x = math::Max(size.x, desired.x);
        size.y += desired.y;
    }

    // 외곽선 두께와 패널 안쪽 여백만큼 둘레를 둔다.
    const float outline = OutlineWidth();
    const Vec4 pad = context_->Style().panelPadding;
    return {size.x + 2 * outline + pad.x + pad.z, size.y + 2 * outline + pad.y + pad.w};
}

Result<void> MenuPanel::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const float outline = OutlineWidth();
    const Vec4 pad = context_->Style().panelPadding;
    const float left = outline + pad.x;
    float content = 0;
    for (usize i = 0; i < ChildCount(); ++i) {
        if (ChildAt(i)->GetVisibility() != Visibility::Collapsed) {
            content += ChildAt(i)->GetDesiredSize().y;
        }
    }

    // 스크롤 범위를 정한다. 위치 막대는 오른쪽 여백 안에 그리므로 항목 폭은 줄이지 않는다.
    maxScroll_ = math::Max(0.0f, content - ViewHeight());
    scroll_ = math::Clamp(scroll_, 0.0f, maxScroll_);
    arranged_ = true;
    if (pendingScroll_ != IndexNone) {
        scroll_ = ScrollTarget(pendingScroll_);
        pendingScroll_ = IndexNone;
    }

    const float width = math::Max(0.0f, geometry.size.x - 2 * outline - pad.x - pad.z);
    float y = ContentTop() - scroll_;
    for (usize i = 0; i < ChildCount(); ++i) {
        Element* item = ChildAt(i);
        if (item->GetVisibility() == Visibility::Collapsed) {
            continue;
        }

        const float height = item->GetDesiredSize().y;
        auto placed = item->ArrangeIfNeeded(
            GetGeometry().MakeChild({width, height}, {1, 0, 0, 1, left, y}, {}, {}));
        if (!placed) {
            return placed;
        }

        y += height;
    }

    return Result<void>::Success();
}

Result<void> MenuPanel::OnPaint(PaintList& list, int32 layer) const noexcept {
    const MenuStyle& style = context_->Style();
    if (isColumn_ || style.background.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    const Brush background = style.background.Resolve(list.Theme(), list.ColorContext());
    const LinearColor white{1, 1, 1, 1};
    return style.glass
               ? AddGlassBackground(list, GetGeometry(), background, *style.glass, white, layer)
               : list.TryAddBrush(GetGeometry(), background, white, layer);
}

Result<void> MenuPanel::OnPaintOverlay(PaintList& list, int32 layer) const noexcept {
    // 넘치는 메뉴는 오른쪽 안쪽에 스크롤 위치 막대를 그린다(보이는 비율만큼의 길이).
    const MenuStyle& style = context_->Style();
    if (maxScroll_ > 0 && style.scrollThumb.mode != BrushMode::None) {
        const float view = ViewHeight();
        const float total = view + maxScroll_;
        const float length = math::Max(style.scrollThumbWidth * 2, view * view / total);
        const float top = ContentTop() + (view - length) * (scroll_ / maxScroll_);
        // 오른쪽 여백(panelPadding.z) 안이다 — 항목 강조와 겹치지 않는다.
        const float thumbWidth = math::Min(style.scrollThumbWidth, style.panelPadding.z);
        const float x = GetGeometry().size.x - OutlineWidth() - style.panelPadding.z +
                        (style.panelPadding.z - thumbWidth) * 0.5f;
        auto drawn = list.TryAddBrush(
            GetGeometry().MakeChild({thumbWidth, length}, {1, 0, 0, 1, x, top}, {}, {}),
            style.scrollThumb.Resolve(list.Theme(), list.ColorContext()), LinearColor{1, 1, 1, 1},
            layer);
        if (!drawn) {
            return drawn;
        }
    }

    // 외곽선은 항목 올림 바탕 위에 그린다(UE "Menu.Outline").
    const StyleBrush& outline = context_->Style().outline;
    if (isColumn_ || outline.mode == BrushMode::None) {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), outline.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

AccessibleRole MenuPanel::GetAccessibleRole() const noexcept {
    return AccessibleRole::Menu;
}

bool MenuPanel::RevealDescendant(const SharedPtr<Element>& child) noexcept {
    for (usize i = 0; child && i < ChildCount(); ++i) {
        if (child->IsWithin(*ChildAt(i))) {
            ScrollIntoView(i);
            return true;
        }
    }

    return false;
}

} // namespace rocks::ui
