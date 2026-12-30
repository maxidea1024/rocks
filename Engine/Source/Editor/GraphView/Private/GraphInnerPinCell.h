#pragma once

#include <Core/Math/Rect.h>
#include <GraphView/GraphNodeInnerPins.h>
#include <UiCore/Element.h>

namespace rocks::editor {

class GraphInnerPinsElement;

// 안쪽 핀 하나의 칸이다(Docs/Design/NodeGraph 11.4.19절 — UE SConvertInnerPin). 핀 그림을 그리고
// 누름을 받아 GraphInnerPinsElement에 넘긴다. 칸 어디에서 끌어도 연결선이 나온다. 읽기 전용이면
// 누름을 받지 않아 노드가 받는다.
class GraphInnerPinCell final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphInnerPinCell, Element)

public:
    GraphInnerPinCell(Allocator& allocator, GraphInnerPinsElement& owner,
                      const GraphInnerPinRef& pin) noexcept;

    // 주인과 끊는다. capture가 칸을 더 잡고 있어도 아무 일도 하지 않는다.
    void Detach() noexcept {
        owner_ = nullptr;
    }

    const GraphInnerPinRef& Pin() const noexcept {
        return pin_;
    }

    bool IsHovered() const noexcept {
        return isHovered_;
    }

    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(ui::PointerSource source, uint32 pointer,
                              uint32 user) noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    ui::PointerReply Press(const ui::PointerEvent& event) noexcept;
    ui::PointerReply Release(const ui::PointerEvent& event) noexcept;

    GraphInnerPinsElement* owner_;
    GraphInnerPinRef pin_;
    bool isHovered_ = false;
};

} // namespace rocks::editor
