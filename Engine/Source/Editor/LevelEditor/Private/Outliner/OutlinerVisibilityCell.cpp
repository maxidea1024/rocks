#include "OutlinerVisibilityCell.h"

#include "OutlinerView.h"

#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>

namespace rocks::editor {

OutlinerVisibilityCell::OutlinerVisibilityCell(Allocator& allocator, OutlinerView& view) noexcept
    : Element(allocator), view_(view) {
}

void OutlinerVisibilityCell::Bind(uint64 key) noexcept {
    key_ = key;
    InvalidatePaint();
}

void OutlinerVisibilityCell::SetRowState(bool selected, bool hovered) noexcept {
    if (rowSelected_ != selected || rowHovered_ != hovered) {
        rowSelected_ = selected;
        rowHovered_ = hovered;
        InvalidatePaint();
    }
}

ui::AccessibleRole OutlinerVisibilityCell::GetAccessibleRole() const noexcept {
    return ui::AccessibleRole::Button;
}

Vec2 OutlinerVisibilityCell::ComputeDesiredSize(float) const noexcept {
    return OutlinerVisibilityIconSize;
}

Result<void> OutlinerVisibilityCell::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    // UE SVisibilityWidget::GetForegroundColor: 보이는 항목의 눈은 올리거나 고른 행에서만 보인다.
    const bool visible = view_.IsRowVisible(key_);
    // Actor가 없는 폴더에는 바꿀 것이 없다(46.5절).
    if (!view_.HasRowEye(key_)) {
        return Result<void>::Success();
    }

    if (visible && !rowHovered_ && !rowSelected_) {
        return Result<void>::Success();
    }

    // 그 밖에는 행의 글자색이다(고른 행이면 고른 색).
    const ui::VectorImageKey image = visible ? OutlinerVisibleIcon : OutlinerHiddenIcon;
    const ui::StyleBrush icon =
        hoverCount_ != 0 && !rowSelected_
            ? ui::StyleBrush::Svg(image, OutlinerVisibilityIconSize, ui::ThemeSlot::ForegroundHover)
            : ui::StyleBrush::SvgForeground(image, OutlinerVisibilityIconSize);
    const ui::Geometry& cell = GetGeometry();
    const Vec2 offset = (cell.size - OutlinerVisibilityIconSize) * 0.5f;
    return list.TryAddBrush(
        cell.MakeChild(OutlinerVisibilityIconSize, {1, 0, 0, 1, offset.x, offset.y}, {}, {}),
        icon.Resolve(list.Theme(), list.ColorContext()), LinearColor{1, 1, 1, 1}, layer);
}

void OutlinerVisibilityCell::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void OutlinerVisibilityCell::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

ui::PointerReply OutlinerVisibilityCell::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (painting_) {
        if (event.source != paintSource_ || event.userId != paintUser_ ||
            event.pointerId != paintPointer_) {
            return Element::OnPointerEvent(event);
        }

        if (event.type == ui::PointerEventType::Move) {
            view_.PaintVisibility(event.position);
        }

        // 기록은 capture가 풀리며 닫힌다(OnPointerCaptureLost).
        const bool ended =
            event.type == ui::PointerEventType::Cancel ||
            (event.type == ui::PointerEventType::Up && event.button == input::MouseButton::Left);
        return {.handled = true, .releaseCapture = ended};
    }

    if (event.type != ui::PointerEventType::Down || event.button != input::MouseButton::Left) {
        return Element::OnPointerEvent(event);
    }

    // 눈 누름은 행을 고르지 않는다(시작하지 못해도 — 원인은 본체가 알린다).
    if (!view_.BeginVisibilityPaint(key_, event.position)) {
        return {.handled = true};
    }

    painting_ = true;
    paintSource_ = event.source;
    paintUser_ = event.userId;
    paintPointer_ = event.pointerId;
    return {.handled = true, .capture = true};
}

void OutlinerVisibilityCell::OnPointerCaptureLost(ui::PointerSource source, uint32 user,
                                                  uint32 pointer) noexcept {
    if (painting_ && source == paintSource_ && user == paintUser_ && pointer == paintPointer_) {
        painting_ = false;
        view_.EndVisibilityPaint();
    }
}

} // namespace rocks::editor
