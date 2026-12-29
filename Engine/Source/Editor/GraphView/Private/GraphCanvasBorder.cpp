#include "GraphGestureRules.h"
#include "GraphPinDirection.h"

#include <Core/Math/MathUtility.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>

// 테두리 노드의 적중과 몸짓이다(Docs/Design/NodeGraph 11.4.23절 GD-V168 — UE
// SStateMachineOutputPin).

namespace rocks::editor {

const GraphNodeElement* GraphCanvas::BorderNode(Guid node) const noexcept {
    const GraphNodeElement* element = FindNodeElement(node);
    return element != nullptr && element->Content().form == GraphNodeForm::Border ? element
                                                                                  : nullptr;
}

Optional<GraphPinRef> GraphCanvas::BorderPin(Guid node,
                                             nodegraph::PinDirection direction) const noexcept {
    const GraphNodeElement* border = BorderNode(node);
    if (border == nullptr) {
        return {};
    }

    const GraphNodeContent& content = border->Content();
    const Array<GraphNodePinContent>& pins =
        direction == nodegraph::PinDirection::Input ? content.inputs : content.outputs;
    return pins.IsEmpty() ? Optional<GraphPinRef>()
                          : Optional<GraphPinRef>(GraphPinRef{node, pins[0].key, direction});
}

void GraphCanvas::HitTestBorder(const GraphNodeElement& node, Vec2 local,
                                GraphHit& hit) const noexcept {
    const Optional<GraphPinRef> pin = BorderPin(hit.node, nodegraph::PinDirection::Output);
    if (pin && !node.Layout().inside.Contains(local)) {
        hit.kind = GraphHitKind::Pin;
        hit.pin = pin->pin;
        hit.direction = pin->direction;
    }
}

GraphHit GraphCanvas::BorderAsNode(GraphHit hit) const noexcept {
    if (hit.kind == GraphHitKind::Pin && BorderNode(hit.node) != nullptr) {
        hit.kind = GraphHitKind::Node;
        hit.pin = Name();
    }

    return hit;
}

bool GraphCanvas::PressBorder(const ui::PointerEvent& event, GraphHit& hit) noexcept {
    if (hit.kind != GraphHitKind::Pin || BorderNode(hit.node) == nullptr) {
        return false;
    }

    if (!WiresEditable() || ControlDown(event.userId) || ShiftDown(event.userId)) {
        hit = BorderAsNode(hit);
        return false;
    }

    // Alt는 핀처럼 끊는다.
    if (AltDown(event.userId)) {
        return false;
    }

    if (event.clickCount == GraphDoubleClickCount) {
        hit = BorderAsNode(hit);
        return false;
    }

    RecordPress(event);
    leftGesture_ = LeftGesture::BorderPress;
    pressNode_ = hit.node;
    pressIsComment_ = false;
    pressPin_ = GraphPinRef{hit.node, hit.pin, hit.direction};
    return true;
}

void GraphCanvas::StartBorderConnect(Vec2 local) noexcept {
    const GraphPinRef pin = pressPin_;
    // 누른 동안 읽기 전용이 되었거나 노드가 사라졌을 수 있다.
    if (WiresEditable() && FindPinSlot(pin).node != nullptr) {
        const GraphPinRef pins[] = {pin};
        (void)BeginConnect(Span<const GraphPinRef>(pins), pin, local);
    }

    if (leftGesture_ != LeftGesture::Connect) {
        ResetLeftGesture();
        leftGesture_ = LeftGesture::Ended;
        return;
    }

    // 끄는 동안은 출발 노드와 그 화살표도 강조하지 않는다.
    SetHoverNode({});
    MoveConnect(local);
}

bool GraphCanvas::StartsConnect(Guid node) const noexcept {
    for (const GraphPinRef& start : connectPins_) {
        if (start.node == node) {
            return true;
        }
    }

    return false;
}

bool GraphCanvas::RefusesConnect(const GraphHit& hit) const noexcept {
    return !connectPins_.IsEmpty() && BorderNode(hit.node) != nullptr && !StartsConnect(hit.node) &&
           !BorderPin(hit.node, OppositePinDirection(connectPins_[0].direction));
}

void GraphCanvas::ApplyBorderDim(const nodegraph::GraphReadView& view,
                                 GraphNodeElement& element) noexcept {
    const Guid node = element.Content().node;
    if (StartsConnect(node)) {
        return;
    }

    const Optional<GraphPinRef> target =
        BorderPin(node, OppositePinDirection(connectPins_[0].direction));
    element.SetNodeDimmed(!target || !AcceptsConnect(view, *target));
}

float GraphCanvas::NodeOpacity(const GraphNodeElement& element) const noexcept {
    const float faded = IsFaded(element.Content().node) ? GraphFadedOpacity : 1.0f;
    return element.NodeDimmed() ? math::Min(faded, nodeStyle_.dimmedNodeAlpha) : faded;
}

} // namespace rocks::editor
