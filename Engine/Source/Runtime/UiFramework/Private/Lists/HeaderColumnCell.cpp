#include "HeaderColumnCell.h"

#include <Core/Math/MathUtility.h>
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
    sortIcon_->SetVisibility(Visibility::Collapsed);
    return Result<void>::Success();
}

void HeaderColumnCell::ApplyHeaderStyle(const HeaderRowStyle& style) noexcept {
    headerStyle_ = style;
    ButtonStyle button;
    button.normal = style.column;
    button.hovered = style.columnHovered;
    button.pressed = style.columnHovered;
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

void HeaderColumnCell::SetSortMode(ColumnSortMode mode) noexcept {
    if (sortMode_ != mode) {
        sortMode_ = mode;
        RefreshSortIcon();
    }
}

void HeaderColumnCell::RefreshSortIcon() noexcept {
    if (!sortIcon_) {
        return;
    }

    if (sortMode_ == ColumnSortMode::None) {
        sortIcon_->SetVisibility(Visibility::Collapsed);
        return;
    }

    Brush brush;
    brush.mode = BrushMode::Image;
    brush.vectorImage = sortMode_ == ColumnSortMode::Ascending ? headerStyle_.sortAscending
                                                               : headerStyle_.sortDescending;
    brush.imageSize = {headerStyle_.sortIconSize, headerStyle_.sortIconSize};
    (void)sortIcon_->SetBrush(brush);
    sortIcon_->SetVisibility(Visibility::HitTestInvisible);
}

void HeaderColumnCell::SetFixedWidth(Optional<float> width) noexcept {
    width_ = width;
    InvalidateLayout();
}

float HeaderColumnCell::ContentWidth() const noexcept {
    return Button::ComputeDesiredSize(MeasuredLayoutScale()).x;
}

Vec2 HeaderColumnCell::ComputeDesiredSize(float scale) const noexcept {
    const Vec2 content = Button::ComputeDesiredSize(scale);
    return {width_ ? width_.Value() : content.x, math::Max(content.y, headerStyle_.rowHeight)};
}

} // namespace rocks::ui
