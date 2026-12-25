#pragma once

#include <Base/Types.h>
#include <UiCore/Element.h>

namespace rocks::editor {

class OutlinerView;

// Outliner 행의 보이기 눈 칸이다(Docs/Design/RocksStrata 44.4.2절 4 — UE SVisibilityWidget). 그
// 행의 임시 숨김을 눈 SVG로 그린다: 보이는 항목은 행을 올리거나 골랐을 때만, 숨긴 항목은 늘
// 보인다. 왼쪽 누름은 행 선택으로 가지 않고 본체의 칠하기(BeginVisibilityPaint)를 연다. 누른 채
// 움직이면 본체가 포인터 자리의 행에 같은 값을 칠하고, 놓거나 capture를 잃으면 기록을 닫는다.
// 값은 쥐지 않는다(그릴 때 본체 모델을 읽는다 — 값이 바뀌면 본체가 InvalidatePaint를 부른다).
class OutlinerVisibilityCell final : public ui::Element {
    ROCKS_UI_ELEMENT(OutlinerVisibilityCell, ui::Element)

public:
    // view는 이 칸보다 오래 산다(행의 본체).
    OutlinerVisibilityCell(Allocator& allocator, OutlinerView& view) noexcept;

    // 이 칸이 보일 항목이다(행이 다시 묶일 때).
    void Bind(uint64 key) noexcept;
    // 행의 고름·올림이다(보이는 항목의 눈을 그릴지 정한다).
    void SetRowState(bool selected, bool hovered) noexcept;

    ui::AccessibleRole GetAccessibleRole() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(ui::PointerSource source, uint32 user,
                              uint32 pointer) noexcept override;

private:
    OutlinerView& view_;
    uint64 key_ = 0;
    uint32 hoverCount_ = 0;
    // 칠하는 중인 포인터다(painting_일 때만 뜻이 있다).
    ui::PointerSource paintSource_ = ui::PointerSource::Mouse;
    uint32 paintUser_ = 0;
    uint32 paintPointer_ = 0;
    bool painting_ = false;
    bool rowSelected_ = false;
    bool rowHovered_ = false;
};

} // namespace rocks::editor
