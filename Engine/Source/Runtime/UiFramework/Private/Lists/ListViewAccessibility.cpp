#include <Core/Diagnostics/Log.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogListAccessibility{"UiFramework.ListAccessibility"};

} // namespace

AccessibleRole ListView::GetAccessibleRole() const noexcept {
    return AccessibleRole::List;
}

AccessibleState ListView::GetAccessibleState() const noexcept {
    AccessibleState state;
    if (selectionMode_ != ListSelectionMode::None) {
        state.multiSelect = selectionMode_ == ListSelectionMode::Multi;
        state.selectionVersion = selectionVersion_;
    }

    return state;
}

Optional<usize> ListView::FindRow(const Element& child) const noexcept {
    for (usize row = 0; row < items_.Size(); ++row) {
        if (ChildAt(row) == &child) {
            return row;
        }
    }

    return {};
}

void ListView::DescribeAccessibleChild(const Element& child, AccessibleItem& item) const noexcept {
    const Optional<usize> row = FindRow(child);
    if (!row) {
        return;
    }

    // 버튼으로 만든 행(콤보 항목 등)도 목록 안에서는 항목이다.
    if (item.role == AccessibleRole::Group || item.role == AccessibleRole::Button) {
        item.role = AccessibleRole::ListItem;
    }

    const TableItem& data = items_[*row];
    item.state.position = data.listIndex + 1;
    item.state.setSize = ItemCount();
    if (selectionMode_ != ListSelectionMode::None && source_.IsItemSelectable(data)) {
        const bool selected = IsSelected(data.key);
        item.state.selected = selected;
        item.actions.Add(AccessibleAction::Select);
        if (selectionMode_ == ListSelectionMode::Multi) {
            item.actions.Add(AccessibleAction::AddToSelection);
        }

        if (selectionMode_ != ListSelectionMode::Single) {
            item.actions.Add(AccessibleAction::RemoveFromSelection);
        }
    }

    if (itemClicked_ || itemDoubleClicked_) {
        item.actions.Add(AccessibleAction::Invoke);
    }
}

bool ListView::PerformAccessibleChildAction(Element& child, AccessibleAction action,
                                            const AccessibleArgument&) noexcept {
    ReanchorIndices();
    const Optional<usize> row = FindRow(child);
    const Optional<uint32> index = row ? RowIndex(*row) : Optional<uint32>{};
    if (!index) {
        // 다시 채움으로 목록에서 빠진 행이다.
        return false;
    }

    const TableItem data = items_[*row];
    const uint64 key = data.key;
    const bool selectable = selectionMode_ != ListSelectionMode::None &&
                            source_.IsItemSelectable(data) && source_.IsRowSelectable(child, data);
    Result<void> changed = Result<void>::Success();
    switch (action) {
    case AccessibleAction::Select:
        if (!selectable) {
            return false;
        }

        SetNavigationIndex(*index, key);
        SetRangeAnchor(*index, key);
        changed = ReplaceSelection(key, SelectionCause::Key);
        break;
    case AccessibleAction::AddToSelection:
        // 하나만 고르는 목록에 더하기를 부탁하면 앞 선택이 사라지므로 받지 않는다.
        if (!selectable || selectionMode_ != ListSelectionMode::Multi) {
            return false;
        }

        SetNavigationIndex(*index, key);
        SetRangeAnchor(*index, key);
        changed = ChangeItemSelection(key, true, SelectionCause::Key);
        break;
    case AccessibleAction::RemoveFromSelection:
        if (!selectable || selectionMode_ == ListSelectionMode::Single) {
            return false;
        }

        changed = ChangeItemSelection(key, false, SelectionCause::Key);
        break;
    case AccessibleAction::Invoke:
        if (!itemClicked_ && !itemDoubleClicked_) {
            return false;
        }

        SetNavigationIndex(*index, key);
        if (selectable) {
            SetRangeAnchor(*index, key);
            changed = ReplaceSelection(key, SelectionCause::Key);
        }

        if (changed) {
            itemClicked_.ExecuteIfBound(key);
            itemDoubleClicked_.ExecuteIfBound(key);
        }

        break;
    case AccessibleAction::Focus:
    case AccessibleAction::Toggle:
    case AccessibleAction::Expand:
    case AccessibleAction::Collapse:
    case AccessibleAction::SetText:
    case AccessibleAction::SetNumber:
    case AccessibleAction::ScrollIntoView:
    case AccessibleAction::SelectText:
    case AccessibleAction::RevealText:
        return false;
    }

    if (!changed) {
        Log::Warning(LogListAccessibility, "The list could not change the selection: {Error}",
                     ErrorCodeName(changed.Error()));
    }

    return static_cast<bool>(changed);
}

bool ListView::RevealInRow(const Element& child) noexcept {
    AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return false;
    }

    const Geometry& place = child.GetGeometry();
    const float top = inverse.Apply(place.render.Apply(Vec2{})).y;
    const float bottom = inverse.Apply(place.render.Apply(place.size)).y;
    const float covered = revealTop_ + revealBottom_;
    const bool fits = covered < GetGeometry().size.y;
    const float viewTop = fits ? revealTop_ : 0.0f;
    const float viewBottom = GetGeometry().size.y - (fits ? revealBottom_ : 0.0f);
    const float down = math::Min(bottom - viewBottom, top - viewTop);
    const float shift = top < viewTop ? top - viewTop : math::Max(0.0f, down);
    return shift == 0 || static_cast<bool>(SetScrollOffset(
                             math::Clamp(offset_ + static_cast<double>(shift), 0.0, maxOffset_)));
}

bool ListView::RevealDescendant(const SharedPtr<Element>& child) noexcept {
    // 배치 중이면 목록이 스스로 초점을 옮기는 것이고(FinishArrangement) 그 행은 방금 맞췄다. 여기서
    // 요청을 남기면 배치가 끝난 뒤에도 지워지지 않아 다음 방향키가 옛 행에서 출발한다.
    if (arranging_) {
        return false;
    }

    for (usize row = 0; child && row < items_.Size(); ++row) {
        if (!child->IsWithin(*ChildAt(row))) {
            continue;
        }

        // 높이가 제각각인 행은 화면보다 높을 수 있다. 행이 아니라 그 안의 요소를 보인다.
        if (heightMode_ == ListRowHeightMode::Measured && child.Get() != ChildAt(row)) {
            return RevealInRow(*child);
        }

        const Optional<uint32> index = RowIndex(row);
        // 이미 보이는 행이 목록의 정렬 설정 때문에 움직이지 않게 가장 적게 옮긴다(53.20절).
        return index && ScrollIndexIntoView(*index, ScrollIntoViewAlignment::Nearest);
    }

    return false;
}

} // namespace rocks::ui
