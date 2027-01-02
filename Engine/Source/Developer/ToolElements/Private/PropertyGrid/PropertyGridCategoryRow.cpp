#include "PropertyGridCategoryRow.h"

#include "PropertyGridText.h"

#include <Core/Diagnostics/Log.h>
#include <ToolElements/ToolElementsLog.h>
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
    header_.Reset();
    // 범주 이름은 원본의 Text다(메타데이터 범주 — 언어를 바꾸면 다시 푼다, Docs/Design/Localization
    // 6.2절 "LZ5a3 구현 규칙").
    auto name = MakeGridLabel(allocator, grid.SharedShaper(), node.item.displayName.text,
                              Typeface::Bold, ColorRef::FromTheme(ThemeSlot::ForegroundHeader));
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    auto header = grid.Source().MakeCategoryHeader(node.item, allocator);
    if (!header) {
        return Result<void>::Failure(header.Error());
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

    // 머리 내용은 이름과 같은 가중치다(UE SDetailCategoryTableRow.cpp 95–115행 — FillWidth(1) 둘).
    if (built && header.Value()) {
        built = stack_->TryAddSlot(
            header.Value(), {.rule = StackSizeRule::Fill, .alignment = StackAlignment::Center});
        if (built) {
            header_ = header.Value();
        }
    }

    highlightName_ = !grid.SearchWords().IsEmpty() && node.matched;
    if (built) {
        built = ApplyNameHighlight(FindUiHostServices());
    }

    InvalidateLayout();
    return built;
}

void PropertyGridCategoryRow::Unbind() noexcept {
    if (stack_) {
        ClearStack(*stack_);
    }

    name_.Reset();
    header_.Reset();
    highlightName_ = false;
    PropertyGridRow::Unbind();
}

Result<void> PropertyGridCategoryRow::ApplyNameHighlight(const UiHostServices* host) noexcept {
    if (!highlightName_ || !name_ || !grid_) {
        return Result<void>::Success();
    }

    return HighlightNameLabel(*name_, host, grid_->GridAllocator(), grid_->SearchWords());
}

void PropertyGridCategoryRow::ApplyTextContext(const UiHostServices& host) noexcept {
    PropertyGridRow::ApplyTextContext(host);
    if (auto highlighted = ApplyNameHighlight(&host); !highlighted) {
        Log::Error(LogToolElements,
                   "The property grid could not highlight a category name: {Error}",
                   ErrorCodeName(highlighted.Error()));
    }
}

Vec2 PropertyGridCategoryRow::ComputeDesiredSize(float) const noexcept {
    const Vec2 content = stack_ ? stack_->GetDesiredSize() : Vec2{};
    return {content.x, math::Max(PropertyGridRowMinHeight, content.y + bottomPadding_) +
                           PropertyGridRowSeparator};
}

Result<void> PropertyGridCategoryRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    const float height =
        math::Max(0.0f, geometry.size.y - bottomPadding_ - PropertyGridRowSeparator);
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

DragOverReply PropertyGridCategoryRow::OnDragOver(const DragEvent& event) noexcept {
    return header_ ? header_->OnDragOver(event) : PropertyGridRow::OnDragOver(event);
}

void PropertyGridCategoryRow::OnDragLeave(const DragEvent& event) noexcept {
    if (header_) {
        header_->OnDragLeave(event);
    }

    PropertyGridRow::OnDragLeave(event);
}

bool PropertyGridCategoryRow::OnDrop(const DragEvent& event) noexcept {
    return header_ ? header_->OnDrop(event) : PropertyGridRow::OnDrop(event);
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
