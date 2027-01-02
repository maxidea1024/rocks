#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/ToolTip.h>

namespace rocks::ui {

namespace {

// 아이콘 칸 폭은 아이콘 + 2다(UE WidthOverride(MenuIconSize + 2) — SMenuEntryBlock.cpp 588행).
constexpr float IconColumnExtra = 2.0f;
// 이름과 설명 사이의 간격이다.
constexpr float DescriptionGap = 2.0f;
// 흐린 항목의 이름과 아이콘의 불투명도다. 꺼진 항목이 아니므로 읽을 수 있어야 한다.
constexpr float DimmedOpacity = 0.45f;
// 항목 아이콘의 불투명도다(UE SMenuEntryBlock이 UseSubduedForeground로 칠한다).
constexpr float IconOpacity = 0.6f;

} // namespace

MenuRow::MenuRow(Allocator& allocator, const SharedPtr<MenuContext>& context) noexcept
    : MenuAnchor(allocator), context_(context) {
    // 항목은 마우스를 뗄 때 실행한다(UE 고른 뒤 닫히는 메뉴 항목의 MouseUp — SMenuEntryBlock.cpp
    // 485–495행). 누를 때 실행해 메뉴를 닫으면 이어지는 뗌이 아래 요소로 간다(20.15절). 터치는
    // 누르고 뗌이다.
    (void)SetInputMethods(ButtonClickMethod::Up, ButtonClickMethod::DownAndUp,
                          ButtonPressMethod::DownAndUp);
    const MenuStyle& style = context_->Style();
    // 기본 메뉴 스타일 값은 늘 유효하다(IsValidStyle 실패는 호출자 스타일 오류뿐).
    (void)SetStyle(style.row);
    (void)SetContentPadding(style.rowPadding);
    // 하위 메뉴는 오른쪽에, 패널의 위쪽을 이 항목의 위쪽에 맞춰 연다(UE MenuPlacement_MenuRight).
    SetPlacement(MenuPlacement::Right);
}

Result<void> MenuRow::Construct(Args&& args) noexcept {
    if (!args.label) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const MenuStyle& style = context_->Style();
    label_ = Move(args.label);
    label_->SetColor(style.label.color);
    auto added = TryAddChild(label_);
    if (added && args.keybinding) {
        keybinding_ = Move(args.keybinding);
        keybinding_->SetColor(style.keybinding.color);
        added = TryAddChild(keybinding_);
    }

    if (added && args.description) {
        description_ = Move(args.description);
        description_->SetColor(style.description.color);
        added = TryAddChild(description_);
        if (added) {
            added = SetAccessibility(Text(), description_->BoundText(), AccessibleBehavior::Auto,
                                     AccessibleBehavior::Custom, true);
        }
    }

    if (!added) {
        return added;
    }

    check_ = args.check;
    checkColumn_ = CheckSize();
    isChecked_ = Move(args.isChecked);
    isUndetermined_ = Move(args.isUndetermined);
    execute_ = Move(args.execute);
    keepsMenuOpen_ = args.keepsMenuOpen;
    isDimmed_ = args.isDimmed;
    if (isDimmed_) {
        if (auto dimmed = label_->SetRenderOpacity(DimmedOpacity); !dimmed) {
            return dimmed;
        }
    }

    icon_ = args.icon;
    overlayIcon_ = args.overlayIcon;
    overlayColor_ = args.overlayColor;
    hasSubMenu_ = static_cast<bool>(args.subMenu);
    if (hasSubMenu_) {
        // 바깥 누름 닫기는 켠 채다 — 부모 메뉴의 다른 곳을 누르면 하위 메뉴만 닫힌다(UE
        // OnMenuContentLostFocus가 새 초점이 든 메뉴 아래 하위 메뉴만 닫는 것 — 20.15절).
        SetMenuFactory(Move(args.subMenu));
        SetOnOpenChanged(Delegate<void(bool)>::CreateLambda(
            [this](bool open) noexcept { OnSubMenuOpenChanged(open); }));
    }

    if (!args.toolTip.IsEmpty()) {
        // 항목이 문구를 쥐고 툴팁을 열 때 묶는다(그 창의 언어 — 툴팁 설명도 질의 때 푼다).
        toolTip_ = Move(args.toolTip);
        describe_ = Move(args.describe);
        auto copied = SetToolTipFactory(
            ToolTipFactory::CreateLambda([this]() noexcept -> Result<SharedPtr<Element>> {
                const Text described = describe_.IsBound() ? describe_.Execute() : Text();
                auto text = context_->MakeLabel(
                    described.IsEmpty() ? toolTip_ : described,
                    FindStyle<ToolTipStyle>(ToolTipStyleName, DefaultToolTipStyle()).text.font);
                if (!text) {
                    return Result<SharedPtr<Element>>::Failure(text.Error());
                }

                Allocator& allocator = context_->GetAllocator();
                auto tip = SharedPtr<ToolTip>::TryMake(allocator, allocator);
                if (!tip) {
                    return Result<SharedPtr<Element>>::Failure(tip.Error());
                }

                auto built = tip.Value()->Construct({.text = Move(text.Value())});
                if (!built) {
                    return Result<SharedPtr<Element>>::Failure(built.Error());
                }

                return Result<SharedPtr<Element>>::Success(Move(tip.Value()));
            }),
            toolTip_);
        if (!copied) {
            return copied;
        }
    }

    SetEnabled(!args.canExecute.IsBound() || args.canExecute.Execute());
    return Result<void>::Success();
}

bool MenuRow::HasSubMenu() const noexcept {
    return hasSubMenu_;
}

bool MenuRow::IsChecked() const noexcept {
    return isChecked_.IsBound() && isChecked_.Execute();
}

bool MenuRow::IsUndetermined() const noexcept {
    return !IsChecked() && isUndetermined_.IsBound() && isUndetermined_.Execute();
}

MenuCheckKind MenuRow::CheckKind() const noexcept {
    return check_;
}

StringView MenuRow::LabelText() const noexcept {
    return label_ ? label_->GetText() : StringView{};
}

VectorImageKey MenuRow::OverlayIcon() const noexcept {
    return overlayIcon_;
}

ColorRef MenuRow::OverlayColor() const noexcept {
    return overlayColor_;
}

Text MenuRow::KeybindingText() const noexcept {
    return keybinding_ ? keybinding_->BoundText().Clone() : Text();
}

VectorImageKey MenuRow::Icon() const noexcept {
    return icon_;
}

bool MenuRow::IsDimmed() const noexcept {
    return isDimmed_;
}

bool MenuRow::IsHighlighted() const noexcept {
    // hover 강조는 키보드로 옮긴 뒤 포인터가 다시 움직일 때까지 끈다(강조 하나 — R16).
    if (MenuAnchor::IsHighlighted() && !(panel_ && panel_->IsKeyboardNavigating())) {
        return true;
    }

    // 키보드로 고른 항목이다(포인터로 옮긴 초점은 hover가 강조한다).
    Application& app = context_->GetApplication();
    if (app.GetFocusCause(0) == FocusCause::Navigation && app.GetFocus(0).Get() == this) {
        return true;
    }

    // 하위 메뉴가 열린 항목은 포인터가 이 패널 밖(하위 메뉴 쪽)에 있는 동안 강조를
    // 유지한다(단계마다 강조 — UE ShouldSubMenuAppearHovered, SMenuEntryBlock.cpp 1136–1141: 열렸고
    // 소유 메뉴가 hover 아님). 패널 위라면 항목 사이 틈·구분선이어도 강조하지 않는다 — 다른 항목을
    // 지나며 내려갈 때 강조가 열린 항목으로 되돌아갔다 오지 않게(19.5절 사용자 보고).
    if (IsOpen()) {
        return !(panel_ && panel_->IsPointerInside());
    }

    return false;
}

void MenuRow::SetPanel(MenuPanel* panel) noexcept {
    panel_ = panel;
}

Result<void> MenuRow::TryAddChild(const SharedPtr<Element>& child) noexcept {
    // 라벨과 단축키 두 자식을 직접 놓는다(Frame의 자식 하나 제한을 쓰지 않는다).
    return Element::TryAddChild(child);
}

bool MenuRow::HasBothColumns() const noexcept {
    return check_ != MenuCheckKind::None && icon_ != VectorImageKey{} &&
           !context_->Style().checksAtEnd;
}

Vec2 MenuRow::CheckSize() const noexcept {
    const MenuStyle& style = context_->Style();
    switch (check_) {
    case MenuCheckKind::Check:
        if (style.checkBox.mode != BrushMode::None) {
            return {style.checkBoxSize + style.checkGap, style.checkBoxSize};
        }

        return {style.checkSize, style.checkSize};
    case MenuCheckKind::Radio:
        return {style.radioSize + style.checkGap, style.radioSize};
    case MenuCheckKind::Mark:
        return {style.checkSize, style.checkSize};
    case MenuCheckKind::None:
        break;
    }

    return {};
}

void MenuRow::SetCheckColumn(Vec2 size) noexcept {
    if (size != checkColumn_) {
        checkColumn_ = size;
        InvalidateLayout();
    }
}

float MenuRow::CheckColumnWidth() const noexcept {
    const MenuStyle& style = context_->Style();
    if (style.sharesIconColumn) {
        // 체크가 아이콘 칸에 놓이므로, 아이콘도 있는 항목만 칸이 하나 더 있다.
        return HasBothColumns()
                   ? style.iconPadding.x + style.iconSize + IconColumnExtra + style.iconPadding.z
                   : 0.0f;
    }

    const float check = style.checksAtEnd ? 0.0f : checkColumn_.x;
    return style.checkPadding.x + check + style.checkPadding.z;
}

float MenuRow::IconColumnWidth() const noexcept {
    const MenuStyle& style = context_->Style();
    return style.sharesIconColumn || icon_ != VectorImageKey{}
               ? style.iconPadding.x + style.iconSize + IconColumnExtra + style.iconPadding.z
               : 0.0f;
}

float MenuRow::TrailingWidth() const noexcept {
    const MenuStyle& style = context_->Style();
    const float check = check_ != MenuCheckKind::None && style.checksAtEnd
                            ? style.subMenuGap + CheckSize().x + IconColumnExtra
                            : 0.0f;
    return check + (hasSubMenu_ ? style.subMenuGap + style.subMenuIconSize : 0.0f);
}

float MenuRow::ContentOffsetY() const noexcept {
    // 눌린 동안 내용을 1 px 내린다(UE Menu.Button 눌림 여백 (0, 3, 0, 1)).
    const MenuStyle& style = context_->Style();
    return IsPressed() ? style.row.pressedPadding.y : style.row.normalPadding.y;
}

Vec2 MenuRow::TextSize() const noexcept {
    const Vec2 label = label_ ? label_->GetDesiredSize() : Vec2{};
    if (!description_) {
        return label;
    }

    const Vec2 description = description_->GetDesiredSize();
    return {math::Max(label.x, description.x),
            label.y + DescriptionGap + description.y + context_->Style().descriptionPadding * 2};
}

Vec2 MenuRow::ComputeDesiredSize(float) const noexcept {
    const MenuStyle& style = context_->Style();
    const Vec4 row = style.rowPadding;
    const Vec4 button = style.row.normalPadding;
    const Vec2 label = TextSize();
    const Vec2 keys = keybinding_ ? keybinding_->GetDesiredSize() : Vec2{};
    float width = row.x + CheckColumnWidth() + IconColumnWidth() + style.labelPadding.x + label.x +
                  style.labelPadding.z + TrailingWidth() + row.z + button.x + button.z;
    if (keybinding_) {
        width +=
            style.keybindingGap + style.keybindingPadding.x + keys.x + style.keybindingPadding.z;
    }

    const float content =
        math::Max(math::Max(label.y, keys.y),
                  math::Max(math::Max(icon_ != VectorImageKey{} ? style.iconSize : 0.0f,
                                      style.checksAtEnd ? CheckSize().y : checkColumn_.y),
                            hasSubMenu_ ? style.subMenuIconSize : 0.0f));
    return {width, content + row.y + row.w + button.y + button.w};
}

Result<void> MenuRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const MenuStyle& style = context_->Style();
    const Vec4 row = style.rowPadding;
    const float top = row.y + ContentOffsetY();
    const float height = math::Max(0.0f, geometry.size.y - row.y - row.w -
                                             style.row.normalPadding.y - style.row.normalPadding.w);
    // line은 글줄의 위쪽이다(칸 안에서). 음수면 칸 가운데에 놓는다.
    const auto place = [&](TextLabel& label, float x, float width, float line = -1) noexcept {
        const float h = math::Min(height, label.GetDesiredSize().y);
        const float y = line < 0 ? (height - h) * 0.5f : line;
        return label.ArrangeIfNeeded(
            GetGeometry().MakeChild({math::Max(0.0f, width), h}, {1, 0, 0, 1, x, top + y}, {}, {}));
    };

    // 단축키는 오른쪽(하위 메뉴 표시 앞)에, 라벨은 아이콘 칸 뒤 남는 폭에 둔다.
    float right = geometry.size.x - row.z - TrailingWidth();
    if (keybinding_) {
        const float keys = keybinding_->GetDesiredSize().x;
        right -= style.keybindingPadding.z + keys;
        auto placed = place(*keybinding_, right, keys);
        if (!placed) {
            return placed;
        }

        right -= style.keybindingPadding.x + style.keybindingGap;
    }

    const float labelX = row.x + CheckColumnWidth() + IconColumnWidth() + style.labelPadding.x;
    const float labelWidth = right - style.labelPadding.z - labelX;
    if (!description_) {
        return place(*label_, labelX, labelWidth);
    }

    const float first = math::Max(0.0f, (height - TextSize().y) * 0.5f) + style.descriptionPadding;
    if (auto placed = place(*label_, labelX, labelWidth, first); !placed) {
        return placed;
    }

    return place(*description_, labelX, labelWidth,
                 first + label_->GetDesiredSize().y + DescriptionGap);
}

Result<void> MenuRow::OnPaintOverlay(PaintList& list, int32 layer) const noexcept {
    auto painted = MenuAnchor::OnPaintOverlay(list, layer);
    if (!painted) {
        return painted;
    }

    const MenuStyle& style = context_->Style();
    const Geometry& geometry = GetGeometry();
    const LinearColor ink = list.ForegroundColor();
    const float middle = geometry.size.y * 0.5f + ContentOffsetY() - style.row.normalPadding.y;
    if (check_ != MenuCheckKind::None) {
        painted = PaintCheck(list, middle, layer);
        if (!painted) {
            return painted;
        }
    }

    // 아이콘은 체크 칸 뒤의 아이콘 칸 가운데다(UE SMenuEntryBlock).
    if (icon_ != VectorImageKey{}) {
        const float columnX = style.rowPadding.x + CheckColumnWidth() + style.iconPadding.x;
        const float columnWidth = style.iconSize + IconColumnExtra;
        const Vec2 size{style.iconSize, style.iconSize};
        const auto at = geometry.MakeChild(
            size, {1, 0, 0, 1, columnX + (columnWidth - size.x) * 0.5f, middle - size.y * 0.5f}, {},
            {});
        LinearColor iconInk = ink;
        iconInk.a *= isDimmed_ ? DimmedOpacity : IconOpacity;
        painted = list.TryAddBrush(at, Brush::Vector(icon_, size), iconInk, layer);
        if (painted && overlayIcon_ != VectorImageKey{}) {
            // 겹침은 아이콘과 같은 자리·크기에 자기 색으로 그린다(UE FSlateIcon overlay). 전경
            // 색이거나 꺼진 행이면 행 글자 색(비활성 흐림 포함)을 따른다(UE는 꺼진 이미지 전체를
            // 흐린다).
            const LinearColor overlayInk =
                overlayColor_.source == ColorSource::Foreground || !IsEnabled()
                    ? iconInk
                    : overlayColor_.Resolve(list.Theme(), list.ColorContext());
            painted = list.TryAddBrush(at, Brush::Vector(overlayIcon_, size), overlayInk, layer);
        }

        if (!painted) {
            return painted;
        }
    }

    if (hasSubMenu_) {
        const Vec2 size{style.subMenuIconSize, style.subMenuIconSize};
        const float x = geometry.size.x - style.rowPadding.z - size.x;
        const auto at = geometry.MakeChild(size, {1, 0, 0, 1, x, middle - size.y * 0.5f}, {}, {});
        painted = list.TryAddBrush(at, Brush::Vector(style.subMenuIcon, size), ink, layer);
    }

    return painted;
}

Result<void> MenuRow::PaintCheck(PaintList& list, float middle, int32 layer) const noexcept {
    const MenuStyle& style = context_->Style();
    const Geometry& geometry = GetGeometry();
    const LinearColor white{1, 1, 1, 1};
    const Vec2 own = CheckSize();
    // 체크 칸의 왼쪽에 붙인다(아이콘 칸에 그리면 그 칸의 가운데).
    float left = style.rowPadding.x + style.checkPadding.x;
    if (style.checksAtEnd) {
        left = geometry.size.x - style.rowPadding.z - TrailingWidth() + style.subMenuGap +
               IconColumnExtra * 0.5f;
    } else if (style.sharesIconColumn) {
        left = style.rowPadding.x + style.iconPadding.x +
               (style.iconSize + IconColumnExtra - own.x) * 0.5f;
    }

    const auto box = [&geometry, left, middle](float size) noexcept {
        return geometry.MakeChild({size, size}, {1, 0, 0, 1, left, middle - size * 0.5f}, {}, {});
    };
    if (check_ == MenuCheckKind::Radio) {
        const StyleBrush& dot =
            IsChecked() ? style.radioOn : (IsPressed() ? style.radioPressed : style.radioOff);
        return list.TryAddBrush(box(style.radioSize),
                                dot.Resolve(list.Theme(), list.ColorContext()), white, layer);
    }

    const Vec2 markSize{style.checkSize, style.checkSize};
    if (check_ == MenuCheckKind::Mark || style.checkBox.mode == BrushMode::None) {
        return IsChecked() ? list.TryAddBrush(box(style.checkSize),
                                              Brush::Vector(style.checkIcon, markSize),
                                              list.ForegroundColor(), layer)
                           : Result<void>::Success();
    }

    auto painted =
        list.TryAddBrush(box(style.checkBoxSize),
                         style.checkBox.Resolve(list.Theme(), list.ColorContext()), white, layer);
    const bool undetermined = IsUndetermined();
    if (!painted || (!undetermined && !IsChecked())) {
        return painted;
    }

    // 표시는 상자 가운데에 흰색으로 그린다.
    const float inset = (style.checkBoxSize - style.checkSize) * 0.5f;
    return list.TryAddBrush(
        geometry.MakeChild(markSize, {1, 0, 0, 1, left + inset, middle - style.checkSize * 0.5f},
                           {}, {}),
        Brush::Vector(undetermined ? icons::Indeterminate : style.checkBoxIcon, markSize), white,
        layer);
}

void MenuRow::OnMouseEnter(uint32 user) noexcept {
    MenuAnchor::OnMouseEnter(user);
    if (!panel_ || !IsEnabled()) {
        return;
    }

    // 포인터가 고른 항목으로 키보드 초점도 옮긴다(Enter가 보이는 항목을 실행하고, 강조가 하나다).
    // 초점 콜백 중이라 Busy면 다음 hover에서 맞춘다.
    panel_->OnPointerMoved();
    if (auto self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{}) {
        (void)context_->GetApplication().SetFocus(user, self, FocusCause::Pointer);
    }

    panel_->OnRowHovered(*this);
}

void MenuRow::OnMouseLeave(uint32 user) noexcept {
    MenuAnchor::OnMouseLeave(user);
    if (!panel_) {
        return;
    }

    panel_->OnRowUnhovered(*this);
    // 포인터로 옮긴 초점은 항목을 떠나면 패널로 돌린다 — 강조 없는 항목을 Enter가 실행하지 않는다.
    // 하위 메뉴가 열린 항목(하위 메뉴로 가는 중)과 키보드로 고른 항목은 그대로 둔다.
    Application& app = context_->GetApplication();
    if (!IsOpen() && app.GetFocus(user).Get() == this &&
        app.GetFocusCause(user) == FocusCause::Pointer) {
        panel_->FocusPanel(user);
    }
}

PointerReply MenuRow::OnPointerEvent(const PointerEvent& event) noexcept {
    if (event.type == PointerEventType::Move && panel_) {
        panel_->OnPointerMoved();
    }

    return MenuAnchor::OnPointerEvent(event);
}

void MenuRow::OnFocusReceived(uint32 user) noexcept {
    MenuAnchor::OnFocusReceived(user);
    InvalidatePaint();
}

void MenuRow::OnFocusLost(uint32 user) noexcept {
    MenuAnchor::OnFocusLost(user);
    InvalidatePaint();
}

Optional<bool> MenuRow::OnQueryShowFocus(FocusCause) const noexcept {
    // 초점은 외곽선이 아니라 Primary 강조로 보인다.
    return false;
}

void MenuRow::Invoke() noexcept {
    OnActivated();
}

Result<void> MenuRow::OpenSubMenuFocused(uint32 user) noexcept {
    if (!hasSubMenu_ || !IsEnabled()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (panel_) {
        panel_->SwitchSubMenu(this);
    }

    auto* sub = StaticElementCast<MenuPanel>(MenuContent());
    if (!sub) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return sub->FocusFirstItem(user) ? Result<void>::Success()
                                     : Result<void>::Failure(ErrorCode::NotFound);
}

void MenuRow::OnSubMenuOpenChanged(bool open) noexcept {
    if (open) {
        return;
    }

    // 하위 메뉴가 닫혔는데 초점이 그 안(이제 트리에서 떨어진 항목)에 있으면 이 항목으로 돌아온다.
    Application& app = context_->GetApplication();
    const auto focus = app.GetFocus(0);
    const auto& root = app.GetRoot();
    if (!focus || !root || focus->IsWithin(*root)) {
        return;
    }

    // 초점 콜백 중(Busy)이면 그대로 둔다 — 떨어진 초점은 다음 입력에서 Application이 지운다.
    if (auto self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{}) {
        (void)app.SetFocus(0, self, app.GetFocusCause(0));
    }
}

KeyReply MenuRow::OnKeyEvent(const KeyEvent& key) noexcept {
    const uint32 user = key.user;
    const input::InputEvent& event = key.input;
    // 오른쪽은 하위 메뉴를 열고 첫 항목으로 간다(키보드 — 외곽선을 잇는다).
    if (event.type == input::InputEventType::KeyDown && event.key == input::Key::Right &&
        hasSubMenu_ && IsEnabled()) {
        // 채우기 실패(빈 하위 메뉴)면 그대로 이 항목에 머문다.
        (void)OpenSubMenuFocused(user);
        return KeyReply::Handled();
    }

    return MenuAnchor::OnKeyEvent(key);
}

void MenuRow::OnActivated() noexcept {
    // 동작이 있는 하위 메뉴 항목은 동작을 한다(UE SMenuEntryBlock::OnClicked 1143–1185행).
    if (hasSubMenu_ && !execute_.IsBound()) {
        Application& app = context_->GetApplication();
        // 키보드(Enter·Space)로 누르면 하위 메뉴 첫 항목으로 가고, 마우스는 열기만 한다.
        // 열기 실패(채우기 오류)면 항목에 머문다 — 메뉴 동작은 실패를 보이지 않는다.
        if (app.GetFocusCause(0) == FocusCause::Navigation && app.GetFocus(0).Get() == this) {
            (void)OpenSubMenuFocused(0);
        } else if (!IsOpen() && panel_) {
            panel_->SwitchSubMenu(this);
        }

        return;
    }

    // 메뉴를 닫으면 이 항목이 트리에서 떨어져 해제될 수 있어 실행 동안 자기와 문맥을 잡아 둔다(UE도
    // 메뉴를 닫은 뒤 실행한다).
    const SharedPtr<Element> self = Parent() ? Parent()->FindChild(this) : SharedPtr<Element>{};
    const SharedPtr<MenuContext> context = context_;
    if (keepsMenuOpen_) {
        execute_.ExecuteIfBound();
        // 다른 항목의 체크도 바뀌었을 수 있다. 실행이 메뉴를 닫았으면 패널에서 떨어졌다.
        if (panel_ && Parent()) {
            panel_->RepaintRows();
        }

        return;
    }

    context->CloseAll();
    execute_.ExecuteIfBound();
}

AccessibleRole MenuRow::GetAccessibleRole() const noexcept {
    return AccessibleRole::MenuItem;
}

AccessibleState MenuRow::GetAccessibleState() const noexcept {
    AccessibleState state = MenuAnchor::GetAccessibleState();
    if (check_ != MenuCheckKind::None) {
        state.checked = IsChecked()        ? AccessibleCheck::Checked
                        : IsUndetermined() ? AccessibleCheck::Mixed
                                           : AccessibleCheck::Unchecked;
    }

    return state;
}

AccessibleActions MenuRow::GetAccessibleActions() const noexcept {
    const AccessibleActions own(check_ == MenuCheckKind::None ? AccessibleAction::Invoke
                                                              : AccessibleAction::Toggle);
    if (!hasSubMenu_) {
        return own;
    }

    AccessibleActions actions = MenuAnchor::GetAccessibleActions();
    if (execute_.IsBound()) {
        actions.Add(own);
    }

    return actions;
}

bool MenuRow::PerformAccessibleAction(AccessibleAction action,
                                      const AccessibleArgument& argument) noexcept {
    if (hasSubMenu_ && action == AccessibleAction::Expand) {
        return IsOpen() || static_cast<bool>(OpenSubMenuFocused(argument.user));
    }

    return MenuAnchor::PerformAccessibleAction(action, argument);
}

} // namespace rocks::ui
