#include <Core/Math/MathUtility.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Scrolling/ScrollBar.h>

// ListView가 맡는 행 모양이다: 행 바탕과 물려주는 글자색(Docs/Design/UiToolkit 53.16.3절).

namespace rocks::ui {

void ListView::SetRowPainting(ListRowPainting painting) noexcept {
    if (rowPainting_ != painting) {
        rowPainting_ = painting;
        RowLookChanged();
    }
}

ListRowPainting ListView::GetRowPainting() const noexcept {
    return rowPainting_;
}

void ListView::SetRowStyle(const TableRowStyle& style) noexcept {
    rowStyleExplicit_ = true;
    if (!(rowStyle_ == style)) {
        rowStyle_ = style;
        RowLookChanged();
    }
}

const TableRowStyle& ListView::GetRowStyle() const noexcept {
    return rowStyle_;
}

void ListView::SyncRowForeground(usize row) noexcept {
    ColorRef color{ColorSource::Foreground};
    if (rowPainting_ != ListRowPainting::None) {
        color = IsSelected(items_[row].key) ? rowStyle_.selectedText : rowStyle_.text;
    }

    // 스타일이 잘못된 색을 담았으면 행은 앞 색을 지킨다(그릴 때 풀 수 없는 색을 넘기지 않는다).
    (void)ChildAt(row)->SetInheritedForeground(color);
}

void ListView::RowLookChanged() noexcept {
    for (usize i = 0; i < items_.Size(); ++i) {
        SyncRowForeground(i);
    }

    InvalidatePaint();
}

void ListView::OnChildHoverChanged(Element& child) noexcept {
    Element::OnChildHoverChanged(child);
    if (rowPainting_ == ListRowPainting::Styled) {
        InvalidatePaint();
    }
}

void ListView::OnFocusWithinChanged(uint32 user, bool within) noexcept {
    Element::OnFocusWithinChanged(user, within);
    // 초점은 선택한 행의 바탕만 바꾼다.
    if (rowPainting_ == ListRowPainting::Styled && !selected_.IsEmpty()) {
        InvalidatePaint();
    }
}

const StyleBrush& ListView::RowBrush(usize row, bool hovered, bool focused) const noexcept {
    const TableItem& item = items_[row];
    if (IsSelected(item.key)) {
        if (focused) {
            return hovered ? rowStyle_.activeHovered : rowStyle_.active;
        }

        return hovered ? rowStyle_.inactiveHovered : rowStyle_.inactive;
    }

    // 고를 수 없는 목록의 행은 올려도 그대로다(UE bAllowSelection).
    const bool lifted = hovered && selectionMode_ != ListSelectionMode::None;
    if (item.listIndex % 2 == 0) {
        return lifted ? rowStyle_.evenRowHovered : rowStyle_.evenRow;
    }

    return lifted ? rowStyle_.oddRowHovered : rowStyle_.oddRow;
}

Result<void> ListView::OnPaint(PaintList& list, int32 layer) const noexcept {
    if (auto painted = Element::OnPaint(list, layer); !painted) {
        return painted;
    }

    if (rowPainting_ != ListRowPainting::Styled || items_.IsEmpty()) {
        return Result<void>::Success();
    }

    // Overlay 배치면 행이 막대 밑까지 가므로 바탕은 막대 왼쪽에서 자른다(반투명 막대에 행 색이
    // 비치지 않게).
    const Geometry& whole = GetGeometry();
    AffineTransform2D inverse;
    const bool clip = bar_ && bar_->GetVisibility() == Visibility::Visible &&
                      barPlacement_ == ScrollBarPlacement::Overlay &&
                      whole.layout.TryInverse(inverse);
    const float barLeft = clip ? inverse.Apply(bar_->GetGeometry().layout.Apply({})).x : 0.0f;
    const Application* app = Application::Find(*this);
    const bool focused = app && app->IsFocusWithin(*this);
    for (usize i = 0; i < items_.Size(); ++i) {
        const Element& row = *ChildAt(i);
        const bool hovered = app && app->IsHoveredByAnyUser(row);
        Geometry box = row.GetGeometry();
        if (clip) {
            const Vec2 origin = inverse.Apply(box.layout.Apply({}));
            const float width = math::Max(0.0f, math::Min(box.size.x, barLeft - origin.x));
            box = whole.MakeChild({width, box.size.y}, {1, 0, 0, 1, origin.x, origin.y}, {}, {});
        }

        const Brush brush =
            RowBrush(i, hovered, focused).Resolve(list.Theme(), list.ColorContext());
        if (auto added = list.TryAddBrush(box, brush, LinearColor{1, 1, 1, 1}, layer); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
