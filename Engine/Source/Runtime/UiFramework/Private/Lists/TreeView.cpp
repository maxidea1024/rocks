#include <UiFramework/Application/Application.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <UiFramework/Lists/TreeView.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogTreeView{"UiFramework.TreeView"};

// 키 처리의 실패를 원인과 함께 경고한다(키는 처리한 것으로 둔다 — 버리지 않는다).
void WarnTreeKeyFailure(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogTreeView, "The tree key could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

TreeView::TreeView(Allocator& allocator, TableRowSource& source) noexcept
    : ListView(allocator, source), expanded_(allocator), visible_(allocator) {
}

TreeView::TreeView(Allocator& allocator, const SharedRef<TableRowSource>& source) noexcept
    : ListView(allocator, source), expanded_(allocator), visible_(allocator) {
}

Result<void> TreeView::SetExpanded(uint64 key, bool expanded) noexcept {
    if (expanded == IsExpanded(key)) {
        return Result<void>::Success();
    }

    if (expanded) {
        auto added = expanded_.Add(key);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }
    } else {
        expanded_.Erase(key);
    }

    Refresh();
    return Result<void>::Success();
}

bool TreeView::IsExpanded(uint64 key) const noexcept {
    return expanded_.Contains(key);
}

void TreeView::Refresh() noexcept {
    // 배치 중이면 ListView가 배치 뒤로 미루고 그때 이 함수를 다시 부른다 — 그 사이 visible_을
    // 다시 만들지 않는다(26.10절).
    if (!IsArranging()) {
        hierarchyDirty_ = true;
    }

    ListView::Refresh();
}

uint32 TreeView::ItemCount() const noexcept {
    return static_cast<uint32>(visible_.Size());
}

TableItem TreeView::ItemAt(uint32 index) const noexcept {
    return visible_[index];
}

Result<void> TreeView::PrepareItems() noexcept {
    if (!hierarchyDirty_) {
        return Result<void>::Success();
    }

    auto rebuilt = RebuildHierarchy(expandAllPending_);
    if (rebuilt) {
        expandAllPending_ = false;
    }

    return rebuilt;
}

Result<void> TreeView::ExpandAll() noexcept {
    // 배치 중이면 다음 다시 채우기에서 모두 펼친다(visible_을 배치 도중 바꾸지 않는다 — 26.10절).
    if (IsArranging()) {
        expandAllPending_ = true;
        Refresh();
        return Result<void>::Success();
    }

    auto result = RebuildHierarchy(true);
    if (result) {
        ListView::Refresh();
    }

    return result;
}

void TreeView::CollapseAll() noexcept {
    expanded_.Clear();
    Refresh();
}

Result<void> TreeView::RebuildHierarchy(bool expandAll) noexcept {
    struct Cursor {
        uint64 parent;
        uint32 next;
        uint32 count;
    };
    Array<Cursor> stack(allocator_);
    Array<TableItem> ordered(allocator_);
    HashSet<uint64> seen(allocator_);
    HashSet<uint64> allExpanded(allocator_);
    auto pushed = stack.TryPushBack({0, 0, source_.RootCount()});
    if (!pushed) {
        return pushed;
    }

    // 펼친 마디만 전위 순회한다. 순환 또는 중복 키가 있으면 이전에 표시하던 목록을 보존한다.
    while (!stack.IsEmpty()) {
        auto& cursor = stack[stack.Size() - 1];
        if (cursor.next == cursor.count) {
            (void)stack.TryRemoveAt(stack.Size() - 1);
            continue;
        }

        if (ordered.Size() == NumericLimits<uint32>::Max()) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        const auto depth = static_cast<uint32>(stack.Size() - 1);
        const auto index = cursor.next++;
        const uint64 key =
            depth == 0 ? source_.RootKey(index) : source_.ChildKey(cursor.parent, index);
        auto inserted = seen.Add(key);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() != InsertOutcome::Inserted) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        // 펼침 화살표용 정보다(31.6절): 자식 있음·펼침·마지막 자식·깊이별 선 bit(그 깊이의 커서에
        // 뒤 형제가 남았으면 선이 이어진다).
        const uint32 children = source_.ChildCount(key);
        const bool open = children != 0 && (expandAll || expanded_.Contains(key));
        uint64 wires = 0;
        for (usize level = 0; level < stack.Size() && level < MaxTableWireDepth; ++level) {
            if (stack[level].next < stack[level].count) {
                wires |= uint64{1} << level;
            }
        }

        const bool last = stack[stack.Size() - 1].next == stack[stack.Size() - 1].count;
        auto stored = ordered.TryPushBack(
            {key, depth, children != 0, open, last, wires, static_cast<uint32>(ordered.Size())});
        if (!stored) {
            return stored;
        }

        if (expandAll || expanded_.Contains(key)) {
            if (children) {
                if (expandAll) {
                    auto marked = allExpanded.Add(key);
                    if (!marked) {
                        return Result<void>::Failure(marked.Error());
                    }
                }

                auto step = stack.TryPushBack({key, 0, children});
                if (!step) {
                    return step;
                }
            }
        }
    }

    if (expandAll) {
        expanded_ = Move(allExpanded);
    }

    visible_ = Move(ordered);
    hierarchyDirty_ = false;
    return Result<void>::Success();
}

Result<void> TreeView::SetExpandedRecursive(uint64 key, bool expanded) noexcept {
    Array<uint64> pending(allocator_);
    HashSet<uint64> seen(allocator_);
    if (auto pushed = pending.TryPushBack(key); !pushed) {
        return pushed;
    }

    bool changed = false;
    while (!pending.IsEmpty()) {
        const uint64 current = pending[pending.Size() - 1];
        (void)pending.TryRemoveAt(pending.Size() - 1);
        auto inserted = seen.Add(current);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() != InsertOutcome::Inserted) {
            continue;
        }

        const uint32 children = source_.ChildCount(current);
        if (children == 0) {
            continue;
        }

        if (expanded && !expanded_.Contains(current)) {
            auto added = expanded_.Add(current);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            changed = true;
        } else if (!expanded && expanded_.Contains(current)) {
            expanded_.Erase(current);
            changed = true;
        }

        for (uint32 child = 0; child < children; ++child) {
            if (auto pushed = pending.TryPushBack(source_.ChildKey(current, child)); !pushed) {
                return pushed;
            }
        }
    }

    if (changed) {
        Refresh();
    }

    return Result<void>::Success();
}

NavigationBoundary TreeView::OnNavigation(uint32 user, FocusDirection direction) noexcept {
    if (direction == FocusDirection::Left || direction == FocusDirection::Right) {
        const Application* app = Application::Find(*this);
        // Alt가 섞인 키는 처리하지 않는다(UE IsAltDown 검사).
        if (!(app && app->IsAltDown(user)) &&
            ApplyExpansionKey(user, direction == FocusDirection::Right)) {
            return NavigationBoundary::Handled();
        }
    }

    return ListView::OnNavigation(user, direction);
}

bool TreeView::ApplyExpansionKey(uint32 user, bool right) noexcept {
    if (auto prepared = PrepareItems(); !prepared) {
        return false;
    }

    const Optional<uint32> anchor = KeyboardAnchor(user);
    if (!anchor || *anchor >= ItemCount()) {
        return false;
    }

    const uint32 index = *anchor;
    const TableItem item = ItemAt(index);
    const bool hasChildren = source_.ChildCount(item.key) > 0;
    const Application* app = Application::Find(*this);
    const bool shift = app && app->IsShiftDown(user);
    // 펼치기·접기는 목록을 다시 채워 행을 다시 만든다 — 초점이 사라지지 않게 같은 항목 행으로
    // 초점만 되돌린다(UE는 항목 행 위젯이 남아 초점이 그대로다, 선택은 바꾸지 않는다).
    const auto keepFocus = [this, key = item.key, user]() noexcept {
        if (auto found = FindIndex(key)) {
            WarnTreeKeyFailure(FocusIndex(found.Value(), user), "restore focus");
        }
    };
    if (right) {
        // 오른쪽은 자식이 있는 항목에만 뜻이 있다(UE "Right only applies to items with children").
        if (!hasChildren) {
            return true;
        }

        if (shift) {
            WarnTreeKeyFailure(SetExpandedRecursive(item.key, true), "expand recursively");
            keepFocus();
        } else if (!IsExpanded(item.key)) {
            WarnTreeKeyFailure(SetExpanded(item.key, true), "expand");
            keepFocus();
        } else if (index + 1 < ItemCount()) {
            WarnTreeKeyFailure(NavigateToIndex(index + 1, user), "move to the first child");
        }

        return true;
    }

    if (hasChildren && shift) {
        WarnTreeKeyFailure(SetExpandedRecursive(item.key, false), "collapse recursively");
        keepFocus();
    } else if (hasChildren && IsExpanded(item.key)) {
        WarnTreeKeyFailure(SetExpanded(item.key, false), "collapse");
        keepFocus();
    } else {
        // 부모는 앞쪽에서 처음 만나는 더 얕은 항목이다(UE 같은 탐색).
        for (uint32 previous = index; previous > 0; --previous) {
            if (ItemAt(previous - 1).depth < item.depth) {
                WarnTreeKeyFailure(NavigateToIndex(previous - 1, user), "move to the parent");
                break;
            }
        }
    }

    return true;
}

} // namespace rocks::ui
