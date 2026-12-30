#include "AccessibilityChanges.h"

namespace rocks::platform {

namespace {

using AccessibilityNodes = Span<const AccessibilityNode>;

// 두 노드의 자식 번호가 순서까지 같은지다.
bool HasSameChildren(AccessibilityNodes before, const AccessibilityNode& old,
                     AccessibilityNodes after, const AccessibilityNode& now) noexcept {
    usize left = old.firstChild;
    usize right = now.firstChild;
    while (left != IndexNone && right != IndexNone) {
        if (before[left].id != after[right].id) {
            return false;
        }

        left = before[left].next;
        right = after[right].next;
    }

    return left == right;
}

usize NodeDepth(AccessibilityNodes nodes, usize index) noexcept {
    usize depth = 0;
    for (usize i = nodes[index].parent; i != IndexNone; i = nodes[i].parent) {
        ++depth;
    }

    return depth;
}

// 두 노드를 모두 품는 가장 깊은 노드다(한쪽이 다른 쪽의 조상이면 그 조상).
usize CommonAncestor(AccessibilityNodes nodes, usize first, usize second) noexcept {
    usize firstDepth = NodeDepth(nodes, first);
    usize secondDepth = NodeDepth(nodes, second);
    while (first != second) {
        if (firstDepth >= secondDepth) {
            first = nodes[first].parent;
            --firstDepth;
        } else {
            second = nodes[second].parent;
            --secondDepth;
        }
    }

    return first;
}

bool HasSameValue(const AccessibilityNode& old, const AccessibilityNode& now) noexcept {
    return old.valueKind == now.valueKind && old.text.View() == now.text.View() &&
           old.number == now.number;
}

bool HasSameUnits(Span<const char16_t> left, Span<const char16_t> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize i = 0; i < left.Size(); ++i) {
        if (left[i] != right[i]) {
            return false;
        }
    }

    return true;
}

// 앞뒤 스냅샷에 모두 있는 글을 비교한다. 새로 생긴 글은 알리지 않는다(초점 알림으로 충분하다).
bool HasNewText(const AccessibilityNode& old, const AccessibilityNode& now) noexcept {
    return old.document && now.document &&
           (old.document->firstLine != now.document->firstLine ||
            !HasSameUnits(old.document->text.View(), now.document->text.View()));
}

bool HasNewTextSelection(const AccessibilityNode& old, const AccessibilityNode& now) noexcept {
    if (!old.document || !now.document) {
        return false;
    }

    // 문서의 일부만 준 글은 스크롤만 해도 글 안의 위치가 달라진다. 문서 자리로 비교한다.
    if (old.document->selectionVersion != 0 && now.document->selectionVersion != 0) {
        return old.document->selectionVersion != now.document->selectionVersion;
    }

    return old.document->anchor != now.document->anchor ||
           old.document->caret != now.document->caret;
}

// 골라진 항목 수를 세며, 앞에 센 목록이면 다시 세지 않는다(모두 고르기에서 항목마다 세지 않게).
class SelectionCounter {
public:
    explicit SelectionCounter(const AccessibilitySnapshot& snapshot) noexcept
        : snapshot_(snapshot) {
    }

    usize Count(usize owner) noexcept {
        if (counted_ && owner == owner_) {
            return count_;
        }

        counted_ = true;
        owner_ = owner;
        count_ = 0;
        const AccessibilityNodes nodes = snapshot_.Nodes();
        for (usize i = 0; i < nodes.Size(); ++i) {
            if (nodes[i].selected && snapshot_.SelectionOwner(i) == owner) {
                ++count_;
                last_ = nodes[i].id;
            }
        }

        return count_;
    }

    // 마지막으로 센 목록에서 골라진 마지막 항목의 번호다(하나뿐이면 그 항목).
    uint32 Last() const noexcept {
        return last_;
    }

private:
    const AccessibilitySnapshot& snapshot_;
    usize owner_ = IndexNone;
    usize count_ = 0;
    uint32 last_ = 0;
    bool counted_ = false;
};

// 변화를 붙이고 첫 실패를 기억한다(비교하는 쪽이 줄마다 실패를 보지 않게).
class ChangeWriter {
public:
    explicit ChangeWriter(Array<AccessibilityChange>& changes) noexcept : changes_(changes) {
    }

    void Add(bool changed, AccessibilityChangeKind kind, uint32 node) noexcept {
        if (changed && result_) {
            result_ = changes_.TryPushBack({kind, node});
        }
    }

    Result<void> Finish() noexcept {
        return Move(result_);
    }

private:
    Array<AccessibilityChange>& changes_;
    Result<void> result_ = Result<void>::Success();
};

// 앞 스냅샷에 없던 고른 항목이 이번에 골라졌는지다. 고른 채 화면 밖에 있던 행이 스크롤로 나타난
// 것은 아니다. owner는 그 항목이 속한 묶음의 번째다.
bool IsNewlySelected(const AccessibilitySnapshot& before, AccessibilityNodes nodes,
                     usize owner) noexcept {
    if (owner == IndexNone) {
        return false;
    }

    const AccessibilityNode* list = before.Find(nodes[owner].id);
    return list && list->selectionVersion != nodes[owner].selectionVersion;
}

void WriteSelection(const AccessibilitySnapshot& before, const AccessibilitySnapshot& after,
                    ChangeWriter& writer) noexcept {
    SelectionCounter counter(after);
    const AccessibilityNodes nodes = after.Nodes();
    for (usize i = 0; i < nodes.Size(); ++i) {
        const AccessibilityNode& now = nodes[i];
        const AccessibilityNode* old = before.Find(now.id);
        if (old ? old->selected == now.selected : !now.selected) {
            continue;
        }

        const usize owner = after.SelectionOwner(i);
        if (!old && !IsNewlySelected(before, nodes, owner)) {
            continue;
        }

        // 하나만 고르는 묶음은 새로 골라진 것이 늘 앞의 것을 바꾼 것이다. 탭 묶음이 여럿인 도킹
        // 영역은 묶음마다 하나씩 골라져 있어 전체 수로는 알 수 없다.
        const bool single =
            owner != IndexNone && nodes[owner].selectionMode == AccessibilitySelectionMode::Single;
        const usize selected = counter.Count(owner);
        if (now.selected) {
            writer.Add(true,
                       single || selected == 1 ? AccessibilityChangeKind::Selected
                                               : AccessibilityChangeKind::AddedToSelection,
                       now.id);
            continue;
        }

        // 다른 항목 하나로 바뀌며 풀린 것은 그 항목의 Selected로 충분하다(UIA 규칙).
        const AccessibilityNode* only = selected == 1 ? before.Find(counter.Last()) : nullptr;
        const bool replaced =
            (single && selected != 0) || (selected == 1 && (!only || !only->selected));
        writer.Add(!replaced, AccessibilityChangeKind::RemovedFromSelection, now.id);
    }
}

// 한 역할의 노드가 새로 생겼거나 사라진 것을 붙인다(메뉴·툴팁).
void WritePopups(const AccessibilitySnapshot& before, const AccessibilitySnapshot& after,
                 AccessibilityRole role, AccessibilityChangeKind opened,
                 AccessibilityChangeKind closed, ChangeWriter& writer) noexcept {
    for (const AccessibilityNode& now : after.Nodes()) {
        writer.Add(now.role == role && !before.Find(now.id), opened, now.id);
    }

    for (const AccessibilityNode& old : before.Nodes()) {
        writer.Add(old.role == role && !after.Find(old.id), closed, AccessibilitySnapshot::RootId);
    }
}

} // namespace

Result<void> CollectAccessibilityChanges(const AccessibilitySnapshot* before,
                                         const AccessibilitySnapshot& after,
                                         Array<AccessibilityChange>& changes) noexcept {
    ChangeWriter writer(changes);
    if (!before) {
        writer.Add(true, AccessibilityChangeKind::Children, AccessibilitySnapshot::RootId);
        writer.Add(after.FocusedId() != 0, AccessibilityChangeKind::Focus, after.FocusedId());
        return writer.Finish();
    }

    const AccessibilityNodes nodes = after.Nodes();
    usize changed = IndexNone;
    for (usize i = 0; i < nodes.Size(); ++i) {
        const AccessibilityNode* old = before->Find(nodes[i].id);
        if (old && !HasSameChildren(before->Nodes(), *old, nodes, nodes[i])) {
            changed = changed == IndexNone ? i : CommonAncestor(nodes, changed, i);
        }
    }

    writer.Add(changed != IndexNone, AccessibilityChangeKind::Children,
               changed == IndexNone ? 0 : nodes[changed].id);
    for (const AccessibilityNode& now : nodes) {
        const AccessibilityNode* old = before->Find(now.id);
        if (!old) {
            continue;
        }

        writer.Add(old->name.View() != now.name.View(), AccessibilityChangeKind::Name, now.id);
        writer.Add(old->description.View() != now.description.View(),
                   AccessibilityChangeKind::Description, now.id);
        writer.Add(old->enabled != now.enabled, AccessibilityChangeKind::Enabled, now.id);
        writer.Add(old->readOnly != now.readOnly, AccessibilityChangeKind::ReadOnly, now.id);
        writer.Add(old->toggle != now.toggle, AccessibilityChangeKind::Toggle, now.id);
        writer.Add(old->expansion != now.expansion, AccessibilityChangeKind::Expansion, now.id);
        writer.Add(!HasSameValue(*old, now), AccessibilityChangeKind::Value, now.id);
        writer.Add(HasNewText(*old, now), AccessibilityChangeKind::Text, now.id);
        writer.Add(HasNewTextSelection(*old, now), AccessibilityChangeKind::TextSelection, now.id);
    }

    WriteSelection(*before, after, writer);
    WritePopups(*before, after, AccessibilityRole::Menu, AccessibilityChangeKind::MenuOpened,
                AccessibilityChangeKind::MenuClosed, writer);
    WritePopups(*before, after, AccessibilityRole::ToolTip, AccessibilityChangeKind::ToolTipOpened,
                AccessibilityChangeKind::ToolTipClosed, writer);
    writer.Add(before->FocusedId() != after.FocusedId() && after.FocusedId() != 0,
               AccessibilityChangeKind::Focus, after.FocusedId());
    return writer.Finish();
}

} // namespace rocks::platform
