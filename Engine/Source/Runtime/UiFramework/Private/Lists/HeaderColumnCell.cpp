#include "HeaderColumnCell.h"
#include "HeaderMenuIcon.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/Image.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

HeaderColumnCell::HeaderColumnCell(Allocator& allocator) noexcept
    : Button(allocator), allocator_(allocator) {
}

Result<void> HeaderColumnCell::Initialize(const SharedPtr<Element>& content,
                                          StackAlignment align) noexcept {
    auto icon = SharedPtr<Image>::TryMake(allocator_, allocator_);
    auto row = SharedPtr<HorizontalStack>::TryMake(allocator_, allocator_);
    if (!icon || !row) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 글자 | 화살표(UE 121–140행 — 화살표는 글자 오른쪽 간격 4).
    StackPanel::SlotArgs slots[2] = {};
    usize count = 0;
    if (content) {
        // 넓을 때는 제 폭 그대로이고(weight 0) 좁을 때만 줄어든다.
        slots[count++] = {.size = {.rule = StackSizeRule::FillContent, .weight = 0},
                          .align = StackAlignment::Center,
                          .content = content};
    }

    slots[count++] = {.align = StackAlignment::Center, .content = icon.Value()};
    auto built = row.Value()->Construct({.slots = Span<const StackPanel::SlotArgs>(slots, count)});
    if (built) {
        built = Construct({.content = row.Value(),
                           .horizontalAlignment = align,
                           .verticalAlignment = StackAlignment::Center,
                           .focusable = false});
    }

    if (!built) {
        return built;
    }

    row_ = row.Value();
    sortIcon_ = icon.Value();
    content_ = content;
    align_ = align;
    sortIcon_->SetVisibility(Visibility::Collapsed);
    return Result<void>::Success();
}

void HeaderColumnCell::ApplyHeaderStyle(const HeaderRowStyle& style) noexcept {
    headerStyle_ = style;
    ButtonStyle button;
    button.normal = style.column;
    // 정렬하지 않는 열은 올려도 그대로다(UE STableColumnHeader::GetHeaderBackgroundBrush).
    button.hovered = sortable_ ? style.columnHovered : style.column;
    button.pressed = button.hovered;
    button.disabled = style.column;
    button.normalPadding = {style.contentPadding, 0, style.contentPadding, 0};
    button.pressedPadding = button.normalPadding;
    button.normalForeground = style.foreground;
    button.hoveredForeground = style.foreground;
    button.pressedForeground = style.foreground;
    button.disabledForeground = style.foreground;
    (void)SetStyle(button);
    // 글자와 화살표 사이다(화살표가 접히면 간격도 없다 — StackPanel 규칙).
    if (row_) {
        (void)row_->SetSpacing(style.sortIconGap);
    }

    RefreshSortIcon();
    InvalidateLayout();
}

void HeaderColumnCell::SetSortable(bool sortable) noexcept {
    if (sortable_ != sortable) {
        sortable_ = sortable;
        ApplyHeaderStyle(headerStyle_);
    }
}

void HeaderColumnCell::MarkSortedByUser() noexcept {
    if (!sortedByUser_) {
        sortedByUser_ = true;
        RefreshSortIcon();
    }
}

void HeaderColumnCell::SetSortMode(ColumnSortMode mode) noexcept {
    if (sortMode_ != mode) {
        sortMode_ = mode;
        RefreshSortIcon();
    }
}

void HeaderColumnCell::SetSortPriority(ColumnSortPriority priority) noexcept {
    if (sortPriority_ != priority) {
        sortPriority_ = priority;
        RefreshSortIcon();
    }
}

void HeaderColumnCell::RefreshSortIcon() noexcept {
    if (!sortIcon_) {
        return;
    }

    if (sortMode_ == ColumnSortMode::None || !sortedByUser_) {
        sortIcon_->SetVisibility(Visibility::Collapsed);
        return;
    }

    Brush brush;
    brush.mode = BrushMode::Image;
    const bool ascending = sortMode_ == ColumnSortMode::Ascending;
    brush.vectorImage =
        sortPriority_ == ColumnSortPriority::Secondary
            ? (ascending ? headerStyle_.secondaryAscending : headerStyle_.secondaryDescending)
            : (ascending ? headerStyle_.sortAscending : headerStyle_.sortDescending);
    brush.imageSize = {headerStyle_.sortIconSize, headerStyle_.sortIconSize};
    (void)sortIcon_->SetBrush(brush);
    (void)sortIcon_->SetColor(ColorRef{ColorSource::Foreground});
    sortIcon_->SetVisibility(Visibility::HitTestInvisible);
}

void HeaderColumnCell::SetFixedWidth(Optional<float> width) noexcept {
    width_ = width;
    InvalidateLayout();
}

Result<void> HeaderColumnCell::SetMenu(MenuAnchor::MenuFactory&& makeMenu) noexcept {
    if (!makeMenu.IsBound()) {
        RemoveMenuButton();
        return Result<void>::Success();
    }

    if (!menu_) {
        if (auto added = AddMenuButton(); !added) {
            return added;
        }
    }

    menu_->SetMenuFactory(Move(makeMenu));
    return Result<void>::Success();
}

Result<void> HeaderColumnCell::AddMenuButton() noexcept {
    auto icon = SharedPtr<HeaderMenuIcon>::TryMake(allocator_, allocator_);
    auto menu = SharedPtr<MenuAnchor>::TryMake(allocator_, allocator_);
    if (!icon || !menu) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = icon.Value()->Initialize();
    if (ready) {
        ready = menu.Value()->Construct({.content = icon.Value()});
    }

    if (ready) {
        ready = menu.Value()->SetStyle(NoBorderButtonStyle());
    }

    if (ready) {
        ready = menu.Value()->SetContentPadding({});
    }

    if (ready) {
        ready = row_->TryAddSlot(menu.Value(), {});
    }

    if (ready && content_) {
        // 칸이 남은 폭을 채워 단추를 오른쪽 끝으로 민다. 가운데나 끝에 맞춘 열은 그 안에서 맞춘다.
        ready = row_->SetSlotLayout(
            *content_,
            {.rule = StackSizeRule::Fill,
             .alignment = StackAlignment::Center,
             .mainAlignment = align_ == StackAlignment::Start ? StackAlignment::Fill : align_});
        if (!ready) {
            (void)row_->RemoveSlot(*menu.Value());
        }
    }

    if (!ready) {
        return ready;
    }

    menu_ = Move(menu.Value());
    menu_->SetFocusable(false);
    menu_->SetOnOpenChanged(
        Delegate<void(bool)>::CreateLambda([this](bool) noexcept { RefreshMenuButton(); }));
    SetContentAlignment(StackAlignment::Fill, StackAlignment::Fill);
    RefreshMenuButton();
    return ready;
}

void HeaderColumnCell::RemoveMenuButton() noexcept {
    if (!menu_) {
        return;
    }

    menu_->SetOnOpenChanged({});
    menu_->DisconnectMenu();
    (void)row_->RemoveSlot(*menu_);
    menu_.Reset();
    if (content_) {
        (void)row_->SetSlotLayout(*content_, {.alignment = StackAlignment::Center});
    }

    SetContentAlignment(align_, StackAlignment::Center);
}

void HeaderColumnCell::RefreshMenuButton() noexcept {
    if (menu_) {
        menu_->SetVisibility(IsHovered() || menu_->IsOpen() ? Visibility::Visible
                                                            : Visibility::Collapsed);
    }
}

MenuAnchor* HeaderColumnCell::MenuButton() const noexcept {
    return menu_.Get();
}

void HeaderColumnCell::OnMouseEnter(uint32 user) noexcept {
    Button::OnMouseEnter(user);
    RefreshMenuButton();
}

void HeaderColumnCell::OnMouseLeave(uint32 user) noexcept {
    Button::OnMouseLeave(user);
    RefreshMenuButton();
}

float HeaderColumnCell::ContentWidth() const noexcept {
    return Button::ComputeDesiredSize(MeasuredLayoutScale()).x;
}

Vec2 HeaderColumnCell::ComputeDesiredSize(float scale) const noexcept {
    const Vec2 content = Button::ComputeDesiredSize(scale);
    return {width_ ? width_.Value() : content.x, math::Max(content.y, headerStyle_.rowHeight)};
}

} // namespace rocks::ui
