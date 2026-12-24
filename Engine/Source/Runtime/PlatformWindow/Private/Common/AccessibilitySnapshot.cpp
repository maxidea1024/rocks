#include <PlatformWindow/Accessibility/AccessibilitySnapshot.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::platform {

namespace {

bool HasValidNumber(const AccessibilityNode& node) noexcept {
    return math::IsFinite(node.number) && math::IsFinite(node.minimum) &&
           math::IsFinite(node.maximum) && math::IsFinite(node.step) &&
           node.minimum <= node.maximum;
}

} // namespace

AccessibilitySnapshot::AccessibilitySnapshot(Allocator& allocator) noexcept
    : nodes_(allocator), indices_(allocator) {
}

Result<usize> AccessibilitySnapshot::TryAdd(AccessibilityNode&& node, usize parent) noexcept {
    const bool root = nodes_.IsEmpty();
    const bool placed =
        root ? parent == IndexNone && node.id == RootId : parent < nodes_.Size() && node.id != 0;
    if (!placed || indices_.Contains(node.id) ||
        (node.password && (!node.text.IsEmpty() || node.document)) ||
        (node.document && !node.document->IsValid()) || (node.focused && focused_ != 0) ||
        (node.valueKind == AccessibilityValueKind::Number && !HasValidNumber(node))) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    const usize index = nodes_.Size();
    const uint32 id = node.id;
    const bool focused = node.focused;
    node.parent = parent;
    node.firstChild = IndexNone;
    node.lastChild = IndexNone;
    node.next = IndexNone;
    node.previous = root ? IndexNone : nodes_[parent].lastChild;
    if (auto added = nodes_.TryPushBack(Move(node)); !added) {
        return Result<usize>::Failure(added.Error());
    }

    if (auto indexed = indices_.Insert(id, index); !indexed) {
        (void)nodes_.TryRemoveAt(index, 1);
        return Result<usize>::Failure(indexed.Error());
    }

    if (!root) {
        AccessibilityNode& owner = nodes_[parent];
        if (owner.lastChild == IndexNone) {
            owner.firstChild = index;
        } else {
            nodes_[owner.lastChild].next = index;
        }

        owner.lastChild = index;
    }

    focused_ = focused ? id : focused_;
    return Result<usize>::Success(index);
}

Span<const AccessibilityNode> AccessibilitySnapshot::Nodes() const noexcept {
    return nodes_.View();
}

const AccessibilityNode* AccessibilitySnapshot::Find(uint32 id) const noexcept {
    const usize index = IndexOf(id);
    return index == IndexNone ? nullptr : &nodes_[index];
}

usize AccessibilitySnapshot::IndexOf(uint32 id) const noexcept {
    const usize* index = indices_.Find(id);
    return index ? *index : IndexNone;
}

uint32 AccessibilitySnapshot::FocusedId() const noexcept {
    return focused_;
}

uint32 AccessibilitySnapshot::NodeAt(IntVec2 point) const noexcept {
    for (usize i = nodes_.Size(); i > 0; --i) {
        const AccessibilityNode& node = nodes_[i - 1];
        if (!node.offscreen && point.x >= node.bounds.min.x && point.x < node.bounds.max.x &&
            point.y >= node.bounds.min.y && point.y < node.bounds.max.y) {
            return node.id;
        }
    }

    return 0;
}

usize AccessibilitySnapshot::SelectionOwner(usize index) const noexcept {
    usize current = index < nodes_.Size() ? nodes_[index].parent : IndexNone;
    while (current != IndexNone &&
           nodes_[current].selectionMode == AccessibilitySelectionMode::None) {
        current = nodes_[current].parent;
    }

    return current;
}

} // namespace rocks::platform
