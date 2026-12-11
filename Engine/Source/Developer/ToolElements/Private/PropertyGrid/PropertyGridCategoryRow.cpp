#include "PropertyGridCategoryRow.h"

#include "PropertyGridText.h"

#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Lists/ExpanderArrow.h>

namespace rocks::ui {

PropertyGridCategoryRow::PropertyGridCategoryRow(Allocator& allocator) noexcept
    : PropertyGridRow(allocator) {
}

ThemeSlot PropertyGridCategoryRow::BackgroundSlot() const noexcept {
    return ThemeSlot::Header;
}

Result<void> PropertyGridCategoryRow::Bind(PropertyGrid& grid, const PropertyGrid::Node& node,
                                           const TableItem& item) noexcept {
    BindCommon(grid, node, item);
    expanded_ = item.expanded;
    Allocator& allocator = grid.GridAllocator();
    if (!stack_) {
        auto stack = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
        auto arrow = SharedPtr<ExpanderArrow>::TryMake(allocator, allocator);
        if (!stack || !arrow) {
            return Result<void>::Failure(!stack ? stack.Error() : arrow.Error());
        }

        stack_ = stack.Value();
        arrow_ = arrow.Value();
        if (auto added = TryAddChild(stack_); !added) {
            return added;
        }
    }

    ClearStack(*stack_);
    // 범주 이름은 모델 글자다(격자 행 이름 현지화는 LZ2d 검토 — FromValue로 묶는다).
    auto name =
        MakeGridLabel(allocator, grid.SharedShaper(), Text::FromValue(node.item.displayName),
                      Typeface::Bold, ColorRef::FromTheme(ThemeSlot::ForegroundHeader));
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    name_ = name.Value();
    name_->SetEllipsisMarker(grid.EllipsisMarker());
    arrow_->Bind(item);
    const PropertyGridSpacing& spacing = grid.Spacing();
    bottomPadding_ = spacing.categoryBottomPadding;
    auto built = stack_->TryAddSlot(arrow_, {.minSize = PropertyGridExpanderWidth,
                                             .before = spacing.expanderPadding,
                                             .alignment = StackAlignment::Center});
    if (built) {
        built = stack_->TryAddSlot(name_, {.rule = StackSizeRule::Fill,
                                           .before = spacing.categoryNamePadding,
                                           .alignment = StackAlignment::Center});
    }

    if (built && !grid.SearchWords().IsEmpty() && node.matched) {
        built = HighlightWords(*name_, grid.GridAllocator(), grid.SearchWords());
    }

    InvalidateLayout();
    return built;
}

void PropertyGridCategoryRow::Unbind() noexcept {
    if (stack_) {
        ClearStack(*stack_);
    }

    name_.Reset();
    PropertyGridRow::Unbind();
}

Vec2 PropertyGridCategoryRow::ComputeDesiredSize(float) const noexcept {
    const Vec2 content = stack_ ? stack_->GetDesiredSize() : Vec2{};
    return {content.x, math::Max(PropertyGridRowMinHeight, content.y + bottomPadding_)};
}

Result<void> PropertyGridCategoryRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    const float height = math::Max(0.0f, geometry.size.y - bottomPadding_);
    return stack_->ArrangeIfNeeded(geometry.MakeChild({geometry.size.x, height}, {}, {}, {}));
}

PointerReply PropertyGridCategoryRow::OnPointerEvent(const PointerEvent& event) noexcept {
    // 행 어디든 왼쪽 누름(두 번 누름 포함)이 펼침을 바꾼다 — Shift면 모든 자손(UE
    // OnMouseButtonDown).
    if (grid_ && event.type == PointerEventType::Down && event.button == input::MouseButton::Left) {
        const Application* app = Application::Find(*this);
        grid_->ToggleExpansion(key_, app && app->IsShiftDown(event.userId));
        return {.handled = true};
    }

    return PropertyGridRow::OnPointerEvent(event);
}

AccessibleRole PropertyGridCategoryRow::GetAccessibleRole() const noexcept {
    return AccessibleRole::TreeItem;
}

AccessibleState PropertyGridCategoryRow::GetAccessibleState() const noexcept {
    return {.expanded = expanded_};
}

Text PropertyGridCategoryRow::DefaultAccessibleText() const noexcept {
    return Text::FromValue(name_ ? name_->GetText() : StringView{});
}

} // namespace rocks::ui
