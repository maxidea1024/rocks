#include "AccessibleTreeBuilder.h"

namespace rocks::ui {

namespace {

// 이름을 정하지 않았을 때 자식 글자를 이어 이름으로 쓰는 역할이다. 이 노드 아래의 글자와 그림은
// 따로 내지 않는다(목록·트리 항목은 칸마다 읽을 수 있게 남긴다 — KeepsPartsBelow).
bool IsNamedByContent(AccessibleRole role) noexcept {
    switch (role) {
    case AccessibleRole::Text:
    case AccessibleRole::Button:
    case AccessibleRole::CheckBox:
    case AccessibleRole::RadioButton:
    case AccessibleRole::ComboBox:
    case AccessibleRole::Link:
    case AccessibleRole::MenuItem:
    case AccessibleRole::ListItem:
    case AccessibleRole::TreeItem:
    case AccessibleRole::TabItem:
    case AccessibleRole::ToolTip:
        return true;
    default:
        return false;
    }
}

bool KeepsPartsBelow(AccessibleRole role) noexcept {
    return role == AccessibleRole::ListItem || role == AccessibleRole::TreeItem;
}

// 이름이 없어도 구조를 알리므로 남기는 역할이다.
bool IsStructural(AccessibleRole role) noexcept {
    switch (role) {
    case AccessibleRole::List:
    case AccessibleRole::ListItem:
    case AccessibleRole::Tree:
    case AccessibleRole::TreeItem:
    case AccessibleRole::Menu:
    case AccessibleRole::Toolbar:
    case AccessibleRole::RadioGroup:
    case AccessibleRole::TabList:
    case AccessibleRole::TabItem:
    case AccessibleRole::ToolTip:
    case AccessibleRole::Separator:
        return true;
    default:
        return false;
    }
}

// 버튼 같은 노드 아래에서 이름에 이미 들어 있는 부분이다.
bool IsPart(AccessibleRole role) noexcept {
    return role == AccessibleRole::Group || role == AccessibleRole::Text ||
           role == AccessibleRole::Image || role == AccessibleRole::Separator;
}

} // namespace

AccessibleTreeBuilder::AccessibleTreeBuilder(Allocator& allocator, const Element* focus) noexcept
    : allocator_(allocator), focus_(focus), pending_(allocator), nodes_(allocator) {
}

Array<AccessibleNode>& AccessibleTreeBuilder::Nodes() noexcept {
    return nodes_;
}

Result<void> AccessibleTreeBuilder::Build(const SharedPtr<Element>& root) noexcept {
    if (!root) {
        return Result<void>::Success();
    }

    auto done = pending_.TryPushBack({.element = root});
    while (done && !pending_.IsEmpty()) {
        const Pending current = Move(pending_[pending_.Size() - 1]);
        (void)pending_.TryRemoveAt(pending_.Size() - 1);
        done = Visit(current);
    }

    return done;
}

Result<void> AccessibleTreeBuilder::PushChildren(const Element& element,
                                                 const Pending& inherited) noexcept {
    if (!element.AllowsAccessibleChildren()) {
        return Result<void>::Success();
    }

    const auto children = element.ActiveChildren();
    for (usize i = children.Size(); i > 0; --i) {
        Pending next = inherited;
        next.element = children[i - 1];
        if (auto added = pending_.TryPushBack(Move(next)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AccessibleTreeBuilder::Describe(const Element& element, const Element* frame,
                                             AccessibleNode& node) const noexcept {
    // 편집 칸은 틀에 정한 이름이 먼저다(안쪽 편집기는 부품이라 앱이 이름을 주지 않는다).
    const bool framed = node.role == AccessibleRole::TextEdit && frame;
    const Element& namer = framed && frame->HasOwnAccessibleText() ? *frame : element;
    if (IsNamedByContent(node.role) || namer.HasOwnAccessibleText()) {
        if (auto named = namer.GetAccessibleText(node.name); !named) {
            return named;
        }
    }

    // 설명은 직접 정한 요약, 툴팁 문구 순서다. 이름을 되풀이하지 않는다.
    const Element* sources[] = {&element, framed ? frame : nullptr};
    for (const Element* source : sources) {
        if (!source || !node.summary.IsEmpty()) {
            continue;
        }

        if (source->HasOwnAccessibleText(true)) {
            if (auto summed = source->GetAccessibleText(node.summary, true); !summed) {
                return summed;
            }
        }

        if (node.summary.IsEmpty() || node.summary.View() == node.name.View()) {
            if (auto tipped = source->GetToolTipText(node.summary); !tipped) {
                return tipped;
            }
        }

        if (node.summary.View() == node.name.View()) {
            node.summary.Clear();
        }
    }

    return Result<void>::Success();
}

Result<void> AccessibleTreeBuilder::ReadText(const Element& element,
                                             AccessibleNode& node) const noexcept {
    auto content = UniquePtr<AccessibleTextContent>::TryMake(allocator_, allocator_);
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    auto read = element.GetAccessibleTextContent(*content.Value());
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (read.Value()) {
        node.document = Move(content.Value());
    }

    return Result<void>::Success();
}

Result<void> AccessibleTreeBuilder::Visit(const Pending& current) noexcept {
    const Element& element = *current.element;
    const Visibility visibility = element.GetVisibility();
    if (visibility == Visibility::Hidden || visibility == Visibility::Collapsed) {
        return Result<void>::Success();
    }

    Pending below;
    below.parent = current.parent;
    below.enabled = current.enabled && element.IsEnabled();
    below.interactive = current.interactive && visibility != Visibility::HitTestInvisible;
    below.named = current.named;
    below.frame = current.frame;
    // 팝업과 지연 장식은 조상 clip 밖 창 위에 그려진다(48.3절).
    const AccessibleClip clip = element.IsPaintDeferred() ? AccessibleClip{} : current.clip;
    // 자를 사각형을 낼 수 없는 요소(무한한 변환 등)의 내용은 보이지 않는 것으로 낸다. 요소 하나
    // 때문에 창 전체가 읽히지 않으면 안 된다(53.14.5절).
    if (auto clipped = clip.Below(element)) {
        below.clip = clipped.Value();
    } else {
        below.clip.area = {.limited = true, .empty = true};
        below.clip.barrier = below.clip.area;
    }

    if (!element.IsAccessible()) {
        return PushChildren(element, below);
    }

    AccessibleItem item;
    item.role = element.GetAccessibleRole();
    item.state = element.GetAccessibleState();
    if (const Element* parent = element.Parent()) {
        parent->DescribeAccessibleChild(element, item);
    }

    // 편집 칸의 틀은 안쪽 편집기와 한 노드다. 이름만 넘긴다.
    if (item.role == AccessibleRole::TextEdit && !element.SupportsKeyboardFocus() &&
        element.FocusDelegate()) {
        if (!below.frame || element.HasOwnAccessibleText()) {
            below.frame = &element;
        }

        return PushChildren(element, below);
    }

    AccessibleNode node(allocator_);
    node.role = item.role;
    node.focusable = element.SupportsKeyboardFocus();
    if (below.interactive) {
        node.actions = item.actions;
        node.actions.Add(element.GetAccessibleActions());
    }

    const bool operable = node.focusable || !node.actions.IsEmpty();
    if (current.named && !operable && IsPart(node.role)) {
        return PushChildren(element, below);
    }

    if (auto valued = element.GetAccessibleValue(node.value); !valued) {
        return valued;
    }

    if (auto described = Describe(element, current.frame, node); !described) {
        return described;
    }

    if (node.name.IsEmpty() && !operable && node.value.kind == AccessibleValueKind::None &&
        !IsStructural(node.role)) {
        return PushChildren(element, below);
    }

    if (node.focusable) {
        node.actions.Add(AccessibleAction::Focus);
    }

    node.actions.Add(AccessibleAction::ScrollIntoView);
    node.parent = current.parent;
    node.state = item.state;
    node.enabled = below.enabled;
    node.focused = focus_ == &element;
    if (auto bounds = element.GetGeometry().WindowBounds()) {
        node.bounds = bounds.Value();
        node.offscreen = !clip.Cut(node.bounds, node.visibleBounds);
    } else {
        node.offscreen = true;
    }

    node.native = WeakPtr<Element>(current.element);
    node.className = element.GetType().name;
    if (node.focused) {
        if (auto read = ReadText(element, node); !read) {
            return read;
        }
    }

    below.parent = nodes_.Size();
    below.named = IsNamedByContent(node.role) && !KeepsPartsBelow(node.role);
    // 숫자 칸과 콤보 상자 안의 편집 칸도 그 이름을 이어받는다. 다른 노드를 지나면 끊긴다.
    const bool holdsEditor =
        node.role == AccessibleRole::SpinBox || node.role == AccessibleRole::ComboBox;
    below.frame = holdsEditor ? &element : nullptr;
    if (auto stored = nodes_.TryPushBack(Move(node)); !stored) {
        return stored;
    }

    return PushChildren(element, below);
}

} // namespace rocks::ui
