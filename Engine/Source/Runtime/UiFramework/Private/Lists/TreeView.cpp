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
    : ListView(allocator, source), expanded_(allocator), ancestors_(allocator), visible_(allocator),
      places_(allocator) {
}

TreeView::TreeView(Allocator& allocator, const SharedRef<TableRowSource>& source) noexcept
    : ListView(allocator, source), expanded_(allocator), ancestors_(allocator), visible_(allocator),
      places_(allocator) {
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

    // 펼침은 남는 항목의 행을 유지한다(UE RequestTreeRefresh — 같은 항목 행 재사용, 53.7.1절 12항).
    RefreshItems();
    const uint64 changed[] = {key};
    NotifyExpansion(changed, expanded);
    return Result<void>::Success();
}

void TreeView::SetOnExpansionChanged(Delegate<void(uint64, bool)>&& callback) noexcept {
    expansionChanged_ = Move(callback);
}

void TreeView::NotifyExpansion(Span<const uint64> keys, bool expanded) noexcept {
    for (uint64 key : keys) {
        expansionChanged_.ExecuteIfBound(key, expanded);
    }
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

void TreeView::RefreshItems() noexcept {
    // Refresh와 같다 — 배치 중이면 ListView가 미루고 그때 다시 부른다.
    if (!IsArranging()) {
        hierarchyDirty_ = true;
    }

    ListView::RefreshItems();
}

uint32 TreeView::ItemCount() const noexcept {
    return static_cast<uint32>(visible_.Size());
}

TableItem TreeView::ItemAt(uint32 index) const noexcept {
    return visible_[index];
}

Optional<uint32> TreeView::LocateItem(uint64 key) const noexcept {
    // 펼친 행 목록을 훑는다(원본의 뿌리 번호가 아니다).
    for (usize i = 0; i < visible_.Size(); ++i) {
        if (visible_[i].key == key) {
            return static_cast<uint32>(i);
        }
    }

    return {};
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
        RefreshItems();
        return Result<void>::Success();
    }

    auto result = RebuildHierarchy(true);
    if (result) {
        ListView::RefreshItems();
    }

    return result;
}

void TreeView::CollapseAll() noexcept {
    Array<uint64> collapsed(allocator_);
    if (expansionChanged_.IsBound()) {
        for (uint64 key : expanded_) {
            if (auto stored = collapsed.TryPushBack(key); !stored) {
                // 접기는 그대로 하고 알림만 빠진다 — 원인을 남긴다.
                Log::Warning(LogTreeView, "The collapsed tree keys could not be listed: {Error}",
                             ErrorCodeName(stored.Error()));
                collapsed.Clear();
                break;
            }
        }
    }

    expanded_.Clear();
    RefreshItems();
    NotifyExpansion(collapsed.View(), false);
}

Result<void> TreeView::RebuildHierarchy(bool expandAll) noexcept {
    NoteHierarchyRebuild();
    // 원본은 이 사이에서 자식을 다시 묻는다(53.7.1절 12항). 실패하면 앞 계층이 남는다.
    source_.BeginHierarchy();
    auto rebuilt = RebuildVisible(expandAll);
    source_.EndHierarchy(static_cast<bool>(rebuilt));
    return rebuilt;
}

Result<void> TreeView::RebuildVisible(bool expandAll) noexcept {
    struct Cursor {
        uint64 parent;
        uint32 next;
        uint32 count;
    };
    Array<Cursor> stack(allocator_);
    Array<TableItem> ordered(allocator_);
    Array<SiblingPlace> places(allocator_);
    HashSet<uint64> seen(allocator_);
    // 모두 펼치기가 새로 펼치는 키다(성공하면 expanded_에 더하고 알린다).
    Array<uint64> newlyExpanded(allocator_);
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
        if (stored) {
            // cursor는 아래에서 stack이 늘면 무효다.
            stored = places.TryPushBack({index + 1, cursor.count});
        }

        if (!stored) {
            return stored;
        }

        if (expandAll || expanded_.Contains(key)) {
            if (children) {
                if (expandAll && !expanded_.Contains(key)) {
                    if (auto marked = newlyExpanded.TryPushBack(key); !marked) {
                        return marked;
                    }
                }

                auto step = stack.TryPushBack({key, 0, children});
                if (!step) {
                    return step;
                }
            }
        }
    }

    for (uint64 key : newlyExpanded) {
        if (auto added = expanded_.Add(key); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    visible_ = Move(ordered);
    places_ = Move(places);
    hierarchyDirty_ = false;
    RefreshSelectionAncestors();
    NotifyExpansion(newlyExpanded.View(), true);
    return Result<void>::Success();
}

Result<void> TreeView::SetExpandedRecursive(uint64 key, bool expanded) noexcept {
    Array<uint64> pending(allocator_);
    HashSet<uint64> seen(allocator_);
    // 바꾼 키다(실패해도 그때까지 바꾼 것은 다시 채우고 알린다).
    Array<uint64> changed(allocator_);
    const auto finish = [this, &changed, expanded](Result<void> result) noexcept {
        if (!changed.IsEmpty()) {
            RefreshItems();
            NotifyExpansion(changed.View(), expanded);
        }

        return result;
    };
    if (auto pushed = pending.TryPushBack(key); !pushed) {
        return pushed;
    }

    while (!pending.IsEmpty()) {
        const uint64 current = pending[pending.Size() - 1];
        if (auto popped = pending.TryRemoveAt(pending.Size() - 1); !popped) {
            return finish(Move(popped));
        }

        auto inserted = seen.Add(current);
        if (!inserted) {
            return finish(Result<void>::Failure(inserted.Error()));
        }

        if (inserted.Value() != InsertOutcome::Inserted) {
            continue;
        }

        const uint32 children = source_.ChildCount(current);
        if (children == 0) {
            continue;
        }

        if (expanded != expanded_.Contains(current)) {
            if (auto noted = changed.TryPushBack(current); !noted) {
                return finish(Move(noted));
            }

            if (expanded) {
                if (auto added = expanded_.Add(current); !added) {
                    // 펼치지 못한 키는 알림에서 뺀다(마지막 칸 지우기).
                    if (auto removed = changed.TryRemoveAt(changed.Size() - 1); !removed) {
                        return finish(Move(removed));
                    }

                    return finish(Result<void>::Failure(added.Error()));
                }
            } else {
                expanded_.Erase(current);
            }
        }

        for (uint32 child = 0; child < children; ++child) {
            if (auto pushed = pending.TryPushBack(source_.ChildKey(current, child)); !pushed) {
                return finish(Move(pushed));
            }
        }
    }

    return finish(Result<void>::Success());
}

void TreeView::SetHighlightsSelectionAncestors(bool highlights) noexcept {
    if (highlightsAncestors_ != highlights) {
        highlightsAncestors_ = highlights;
        RefreshSelectionAncestors();
    }
}

void TreeView::RefreshSelectionAncestors() noexcept {
    ancestors_.Clear();
    if (highlightsAncestors_) {
        if (auto collected = CollectSelectionAncestors(); !collected) {
            // 강조만 빠진다.
            ancestors_.Clear();
            Log::Warning(LogTreeView,
                         "The parents of the selected rows could not be listed: {Error}",
                         ErrorCodeName(collected.Error()));
        }
    }

    InvalidatePaint();
}

Result<void> TreeView::CollectSelectionAncestors() noexcept {
    // 보이는 행(전위 순서)을 뒤에서부터 본다. 깊이 d인 행에서 거슬러 올라가 처음 만나는 깊이 d−1인
    // 행이 부모다. wanted는 부모를 찾는 중인 행의 깊이이고, 그사이에 만난 고른 행도 위에서 같은
    // 조상으로 모이므로 하나만 기억하면 된다.
    uint32 wanted = 0;
    for (usize at = visible_.Size(); at > 0; --at) {
        const TableItem& item = visible_[at - 1];
        const bool ancestor = wanted != 0 && item.depth + 1 == wanted;
        if (ancestor) {
            if (auto added = ancestors_.Add(item.key); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        if (ancestor || IsSelected(item.key)) {
            wanted = item.depth;
        }
    }

    Array<uint64> hidden(allocator_);
    if (auto listed = source_.AppendSelectionAncestors(hidden); !listed) {
        return listed;
    }

    for (const uint64 key : hidden) {
        if (auto added = ancestors_.Add(key); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

void TreeView::OnSelectionUpdated() noexcept {
    if (highlightsAncestors_) {
        RefreshSelectionAncestors();
    }
}

bool TreeView::IsItemHighlighted(uint64 key) const noexcept {
    return ancestors_.Contains(key);
}

void TreeView::OnItemDoubleClicked(const TableItem& item) noexcept {
    if (item.hasChildren) {
        WarnTreeKeyFailure(SetExpanded(item.key, !IsExpanded(item.key)), "toggle the pressed row");
    }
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

AccessibleRole TreeView::GetAccessibleRole() const noexcept {
    return AccessibleRole::Tree;
}

void TreeView::DescribeAccessibleChild(const Element& child, AccessibleItem& item) const noexcept {
    const Optional<usize> row = FindRow(child);
    if (!row) {
        return;
    }

    if (item.role == AccessibleRole::Group || item.role == AccessibleRole::Button) {
        item.role = AccessibleRole::TreeItem;
    }

    ListView::DescribeAccessibleChild(child, item);
    const TableItem data = ItemAtRow(*row);
    item.state.level = data.depth + 1;
    // 다시 채운 뒤 배치 전이면 붙은 행의 번호가 옛 목록 기준이라, 같은 키일 때만 순서를 안다.
    const bool placed =
        data.listIndex < visible_.Size() && visible_[data.listIndex].key == data.key;
    item.state.position = placed ? places_[data.listIndex].position : 0;
    item.state.setSize = placed ? places_[data.listIndex].count : 0;
    if (data.hasChildren) {
        item.state.expanded = IsExpanded(data.key);
        item.actions.Add(AccessibleAction::Expand);
        item.actions.Add(AccessibleAction::Collapse);
    }
}

bool TreeView::PerformAccessibleChildAction(Element& child, AccessibleAction action,
                                            const AccessibleArgument& argument) noexcept {
    if (action != AccessibleAction::Expand && action != AccessibleAction::Collapse) {
        return ListView::PerformAccessibleChildAction(child, action, argument);
    }

    const Optional<usize> row = FindRow(child);
    if (!row || !ItemAtRow(*row).hasChildren) {
        return false;
    }

    return static_cast<bool>(SetExpanded(ItemAtRow(*row).key, action == AccessibleAction::Expand));
}

} // namespace rocks::ui
