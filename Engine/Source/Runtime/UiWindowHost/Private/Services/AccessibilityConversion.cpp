#include "AccessibilityConversion.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::ui {

namespace {

constexpr platform::AccessibilityAction AllAccessibilityActions[] = {
    platform::AccessibilityAction::Focus,
    platform::AccessibilityAction::Invoke,
    platform::AccessibilityAction::Toggle,
    platform::AccessibilityAction::Expand,
    platform::AccessibilityAction::Collapse,
    platform::AccessibilityAction::SetText,
    platform::AccessibilityAction::SetNumber,
    platform::AccessibilityAction::Select,
    platform::AccessibilityAction::AddToSelection,
    platform::AccessibilityAction::RemoveFromSelection,
    platform::AccessibilityAction::ScrollIntoView,
    platform::AccessibilityAction::SelectText,
    platform::AccessibilityAction::RevealText};

platform::AccessibilityToggle ToAccessibilityToggle(AccessibleCheck check) noexcept {
    switch (check) {
    case AccessibleCheck::Checked:
        return platform::AccessibilityToggle::On;
    case AccessibleCheck::Mixed:
        return platform::AccessibilityToggle::Mixed;
    case AccessibleCheck::Unchecked:
        break;
    }

    return platform::AccessibilityToggle::Off;
}

void FillState(const AccessibleState& state, platform::AccessibilityNode& node) noexcept {
    if (state.checked) {
        // OS의 라디오 단추는 체크가 아니라 고른 항목이다.
        if (node.role == platform::AccessibilityRole::RadioButton) {
            node.selectable = true;
            node.selected = *state.checked == AccessibleCheck::Checked;
        } else {
            node.toggle = ToAccessibilityToggle(*state.checked);
        }
    }

    if (state.selected) {
        node.selectable = true;
        node.selected = *state.selected;
    }

    if (state.expanded) {
        node.expansion = *state.expanded ? platform::AccessibilityExpansion::Expanded
                                         : platform::AccessibilityExpansion::Collapsed;
    }

    if (state.multiSelect) {
        node.selectionMode = *state.multiSelect ? platform::AccessibilitySelectionMode::Multiple
                                                : platform::AccessibilitySelectionMode::Single;
        node.selectionVersion = state.selectionVersion;
    }

    node.level = state.level;
    node.position = state.position;
    node.setSize = state.setSize;
}

void FillValue(AccessibleValue&& value, platform::AccessibilityNode& node) noexcept {
    node.readOnly = value.readOnly;
    if (value.kind == AccessibleValueKind::Text) {
        node.valueKind = platform::AccessibilityValueKind::Text;
        node.password = value.password;
        if (!value.password) {
            node.text = Move(value.text);
        }
    } else if (value.kind == AccessibleValueKind::Number && value.minimum <= value.maximum) {
        node.valueKind = platform::AccessibilityValueKind::Number;
        node.number = value.number;
        node.minimum = value.minimum;
        node.maximum = value.maximum;
        node.step = value.step;
    }
}

// 창 안에 보이는 정수 사각형이다. 보이지 않으면 거짓이다.
bool VisibleRect(const AccessibleNode& node, const Box2<float>& client, IntRect& rect) noexcept {
    if (node.offscreen) {
        return false;
    }

    auto shown = node.visibleBounds.TryIntersection(client);
    if (!shown) {
        return false;
    }

    const Box2<float> box = shown.Value();
    return math::TryRoundToInt32(box.min.x, rect.min.x) &&
           math::TryRoundToInt32(box.min.y, rect.min.y) &&
           math::TryRoundToInt32(box.max.x, rect.max.x) &&
           math::TryRoundToInt32(box.max.y, rect.max.y) && !rect.IsEmpty();
}

} // namespace

platform::AccessibilityRole ToAccessibilityRole(AccessibleRole role) noexcept {
    switch (role) {
    case AccessibleRole::Group:
        return platform::AccessibilityRole::Group;
    case AccessibleRole::Text:
        return platform::AccessibilityRole::Text;
    case AccessibleRole::Button:
        return platform::AccessibilityRole::Button;
    case AccessibleRole::CheckBox:
        return platform::AccessibilityRole::CheckBox;
    case AccessibleRole::Slider:
        return platform::AccessibilityRole::Slider;
    case AccessibleRole::ScrollBar:
        return platform::AccessibilityRole::ScrollBar;
    case AccessibleRole::SpinBox:
        return platform::AccessibilityRole::SpinBox;
    case AccessibleRole::Image:
        return platform::AccessibilityRole::Image;
    case AccessibleRole::Progress:
        return platform::AccessibilityRole::ProgressBar;
    case AccessibleRole::List:
        return platform::AccessibilityRole::List;
    case AccessibleRole::Link:
        return platform::AccessibilityRole::Link;
    case AccessibleRole::RadioButton:
        return platform::AccessibilityRole::RadioButton;
    case AccessibleRole::RadioGroup:
        return platform::AccessibilityRole::RadioGroup;
    case AccessibleRole::ComboBox:
        return platform::AccessibilityRole::ComboBox;
    case AccessibleRole::TreeItem:
        return platform::AccessibilityRole::TreeItem;
    case AccessibleRole::Toolbar:
        return platform::AccessibilityRole::Toolbar;
    case AccessibleRole::MenuItem:
        return platform::AccessibilityRole::MenuItem;
    case AccessibleRole::ListItem:
        return platform::AccessibilityRole::ListItem;
    case AccessibleRole::Tree:
        return platform::AccessibilityRole::Tree;
    case AccessibleRole::TextEdit:
        return platform::AccessibilityRole::TextEdit;
    case AccessibleRole::TabItem:
        return platform::AccessibilityRole::TabItem;
    case AccessibleRole::TabList:
        return platform::AccessibilityRole::TabList;
    case AccessibleRole::Menu:
        return platform::AccessibilityRole::Menu;
    case AccessibleRole::ToolTip:
        return platform::AccessibilityRole::ToolTip;
    case AccessibleRole::Separator:
        return platform::AccessibilityRole::Separator;
    }

    return platform::AccessibilityRole::Group;
}

AccessibleAction ToAccessibleAction(platform::AccessibilityAction action) noexcept {
    switch (action) {
    case platform::AccessibilityAction::Focus:
        return AccessibleAction::Focus;
    case platform::AccessibilityAction::Invoke:
        return AccessibleAction::Invoke;
    case platform::AccessibilityAction::Toggle:
        return AccessibleAction::Toggle;
    case platform::AccessibilityAction::Expand:
        return AccessibleAction::Expand;
    case platform::AccessibilityAction::Collapse:
        return AccessibleAction::Collapse;
    case platform::AccessibilityAction::SetText:
        return AccessibleAction::SetText;
    case platform::AccessibilityAction::SetNumber:
        return AccessibleAction::SetNumber;
    case platform::AccessibilityAction::Select:
        return AccessibleAction::Select;
    case platform::AccessibilityAction::AddToSelection:
        return AccessibleAction::AddToSelection;
    case platform::AccessibilityAction::RemoveFromSelection:
        return AccessibleAction::RemoveFromSelection;
    case platform::AccessibilityAction::SelectText:
        return AccessibleAction::SelectText;
    case platform::AccessibilityAction::RevealText:
        return AccessibleAction::RevealText;
    case platform::AccessibilityAction::ScrollIntoView:
        break;
    }

    return AccessibleAction::ScrollIntoView;
}

Result<UniquePtr<platform::AccessibilityText>>
ToAccessibilityText(Allocator& allocator, AccessibleTextContent&& source) noexcept {
    using Made = Result<UniquePtr<platform::AccessibilityText>>;
    auto made = UniquePtr<platform::AccessibilityText>::TryMake(allocator, allocator);
    if (!made) {
        return made;
    }

    platform::AccessibilityText& target = *made.Value();
    if (auto reserved = target.characters.TryReserve(source.characters.Size()); !reserved) {
        return Made::Failure(reserved.Error());
    }

    if (auto reserved = target.lines.TryReserve(source.lines.Size()); !reserved) {
        return Made::Failure(reserved.Error());
    }

    for (const AccessibleTextCharacter& item : source.characters) {
        (void)target.characters.TryPushBack(
            {.begin = item.begin, .left = item.left, .right = item.right});
    }

    for (const AccessibleTextLine& item : source.lines) {
        (void)target.lines.TryPushBack(
            {.begin = item.begin, .top = item.top, .bottom = item.bottom});
    }

    target.text = Move(source.text);
    target.words = Move(source.words);
    target.anchor = source.anchor;
    target.caret = source.caret;
    target.firstLine = source.firstLine;
    target.selectionVersion = source.selectionVersion;
    return made;
}

void FillAccessibilityNode(AccessibleNode&& source, const Box2<float>& client,
                           platform::AccessibilityNode& node) noexcept {
    node.role = ToAccessibilityRole(source.role);
    node.className = source.className;
    node.enabled = source.enabled;
    node.focusable = source.focusable;
    IntRect rect;
    node.offscreen = !VisibleRect(source, client, rect);
    node.bounds = node.offscreen ? IntRect{} : rect;
    node.name = Move(source.name);
    node.description = Move(source.summary);
    FillState(source.state, node);
    FillValue(Move(source.value), node);
    for (const platform::AccessibilityAction action : AllAccessibilityActions) {
        if (source.actions.Contains(ToAccessibleAction(action))) {
            node.actions.Add(action);
        }
    }
}

} // namespace rocks::ui
