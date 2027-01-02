#include "PropertyGridAdvancedRow.h"

#include "PropertyGridText.h"

#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Lists/ExpanderArrow.h>

namespace rocks::ui {

namespace {

// 화살표 아이콘 크기다. 범주 행의 펼침 화살표와 같아야 화살표와 이름이 한 줄에 맞는다.
constexpr Vec2 AdvancedArrowSize{ExpanderArrowSize, ExpanderArrowSize};
// 강제로 펼친(눌러도 바뀌지 않는) 행의 흐림이다(UE 비활성 버튼).
constexpr float ForcedOpacity = 0.45f;

} // namespace

PropertyGridAdvancedRow::PropertyGridAdvancedRow(Allocator& allocator) noexcept
    : PropertyGridRow(allocator) {
}

uint64 PropertyGridAdvancedRow::CategoryKey() const noexcept {
    return category_;
}

Result<void> PropertyGridAdvancedRow::Bind(PropertyGrid& grid, const PropertyGrid::Node& node,
                                           const TableItem& item) noexcept {
    BindCommon(grid, node, item);
    stripe_.Reset();
    category_ = item.key & ~PropertyGridAdvancedKeyBit;
    forced_ = grid.IsAdvancedForced(category_);
    expanded_ = forced_ || grid.IsAdvancedExpanded(category_);
    Allocator& allocator = grid.GridAllocator();
    if (!stack_) {
        auto stack = SharedPtr<HorizontalStack>::TryMake(allocator, allocator);
        auto arrow = SharedPtr<Frame>::TryMake(allocator, allocator);
        auto label =
            MakeGridLabel(allocator, grid.SharedShaper(), PropertyGridAdvancedLabel, Typeface::Bold,
                          ColorRef::FromTheme(ThemeSlot::ForegroundHeader));
        if (!stack || !arrow || !label) {
            return Result<void>::Failure(!stack   ? stack.Error()
                                         : !arrow ? arrow.Error()
                                                  : label.Error());
        }

        stack_ = stack.Value();
        arrow_ = arrow.Value();
        label_ = label.Value();
        arrow_->SetDesiredSize(AdvancedArrowSize);
        arrow_->SetVisibility(Visibility::HitTestInvisible);
        auto built = stack_->TryAddSlot(arrow_, {.alignment = StackAlignment::Center});
        if (built) {
            built = stack_->TryAddSlot(
                label_, {.rule = StackSizeRule::Fill, .alignment = StackAlignment::Center});
        }

        if (built) {
            built = TryAddChild(stack_);
        }

        if (!built) {
            return built;
        }
    }

    // 칸은 한 번 짓고 다시 쓰므로 묶을 때마다 격자 여백을 넣는다(바뀌지 않았으면 setter가 그대로).
    auto spaced = stack_->SetSlotBefore(*arrow_, grid.Spacing().expanderPadding);
    if (spaced) {
        spaced = stack_->SetSlotBefore(*label_, grid.Spacing().categoryNamePadding);
    }

    if (!spaced) {
        return spaced;
    }

    // 화살표는 흐린 전경색이다(UE SDetailAdvancedDropdownNode).
    StyleBrush arrow = StyleBrush::Svg(expanded_ ? icons::CaretDown : icons::CaretRight,
                                       AdvancedArrowSize, ThemeSlot::Foreground);
    arrow.fill = ColorRef{ColorSource::SubduedForeground};
    auto icon = arrow_->SetStyleBrush(arrow);
    if (!icon) {
        return icon;
    }

    if (auto faded = stack_->SetRenderOpacity(forced_ ? ForcedOpacity : 1.0f); !faded) {
        return faded;
    }

    auto tip = SetTextToolTip(*this, allocator, grid.SharedShaper(),
                              expanded_ ? PropertyGridHideAdvancedToolTip
                                        : PropertyGridShowAdvancedToolTip);
    InvalidateLayout();
    return tip;
}

void PropertyGridAdvancedRow::Unbind() noexcept {
    category_ = 0;
    PropertyGridRow::Unbind();
}

Vec2 PropertyGridAdvancedRow::ComputeDesiredSize(float) const noexcept {
    const Vec2 content = stack_ ? stack_->GetDesiredSize() : Vec2{};
    return {content.x, math::Max(PropertyGridRowMinHeight, content.y) + PropertyGridRowSeparator};
}

Result<void> PropertyGridAdvancedRow::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const float height = math::Max(0.0f, geometry.size.y - PropertyGridRowSeparator);
    return stack_
               ? stack_->ArrangeIfNeeded(geometry.MakeChild({geometry.size.x, height}, {}, {}, {}))
               : Result<void>::Success();
}

PointerReply PropertyGridAdvancedRow::OnPointerEvent(const PointerEvent& event) noexcept {
    if (grid_ && event.type == PointerEventType::Down && event.button == input::MouseButton::Left) {
        if (!forced_) {
            grid_->ToggleAdvanced(category_);
        }

        return {.handled = true};
    }

    return PropertyGridRow::OnPointerEvent(event);
}

KeyReply PropertyGridAdvancedRow::OnKeyEvent(const KeyEvent& key) noexcept {
    const input::InputEvent& event = key.input;
    if (grid_ && event.type == input::InputEventType::KeyDown &&
        (event.key == input::Key::Enter || event.key == input::Key::Space)) {
        if (!forced_) {
            grid_->ToggleAdvanced(category_, key.user);
        }

        return KeyReply::FromHandled(true);
    }

    return PropertyGridRow::OnKeyEvent(key);
}

NavigationBoundary PropertyGridAdvancedRow::OnNavigation(uint32 user,
                                                         FocusDirection direction) noexcept {
    // 오른쪽은 접혀 있을 때 펼치고, 왼쪽은 펼쳐져 있을 때 접는다(그 밖은 트리 이동 — 왼쪽은 부모).
    const bool right = direction == FocusDirection::Right;
    if (grid_ && !forced_ && (right || direction == FocusDirection::Left) && right != expanded_) {
        grid_->ToggleAdvanced(category_, user);
        return NavigationBoundary::Handled();
    }

    return PropertyGridRow::OnNavigation(user, direction);
}

AccessibleRole PropertyGridAdvancedRow::GetAccessibleRole() const noexcept {
    return AccessibleRole::TreeItem;
}

AccessibleState PropertyGridAdvancedRow::GetAccessibleState() const noexcept {
    return {.expanded = expanded_};
}

Text PropertyGridAdvancedRow::DefaultAccessibleText() const noexcept {
    return PropertyGridAdvancedLabel;
}

AccessibleActions PropertyGridAdvancedRow::GetAccessibleActions() const noexcept {
    AccessibleActions actions;
    if (grid_ && !forced_) {
        actions.Add(AccessibleAction::Expand);
        actions.Add(AccessibleAction::Collapse);
    }

    return actions;
}

bool PropertyGridAdvancedRow::PerformAccessibleAction(AccessibleAction action,
                                                      const AccessibleArgument& argument) noexcept {
    if (!GetAccessibleActions().Contains(action)) {
        return false;
    }

    if (expanded_ != (action == AccessibleAction::Expand)) {
        grid_->ToggleAdvanced(category_, argument.user);
    }

    return true;
}

} // namespace rocks::ui
