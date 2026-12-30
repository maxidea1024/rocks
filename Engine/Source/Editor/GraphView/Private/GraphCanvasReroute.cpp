#include "GraphPinDirection.h"
#include "GraphWireLayer.h"

#include <Base/InitializerList.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>

// 재경유 점의 핀 고르기·색·흐르는 방향이다(Docs/Design/NodeGraph 11.4.15절 NG6c1 — UE
// SGraphNodeKnot·FKismetConnectionDrawingPolicy::ShouldChangeTangentForKnot).

namespace rocks::editor {

namespace {

// 간선의 side 쪽 끝 핀이다.
GraphPinRef EdgeEndPin(const nodegraph::GraphEdge& edge, nodegraph::PinDirection side) noexcept {
    return side == nodegraph::PinDirection::Output ? GraphPinRef{edge.fromNode, edge.fromPin, side}
                                                   : GraphPinRef{edge.toNode, edge.toPin, side};
}

bool ContainsPin(Span<const GraphPinRef> pins, const GraphPinRef& pin) noexcept {
    for (const GraphPinRef& kept : pins) {
        if (kept == pin) {
            return true;
        }
    }

    return false;
}

} // namespace

const GraphNodeElement* GraphCanvas::RerouteDot(Guid node) const noexcept {
    const GraphNodeElement* element = FindNodeElement(node);
    return element != nullptr && element->Content().reroute ? element : nullptr;
}

Optional<GraphPinRef> GraphCanvas::ReroutePin(Guid node,
                                              nodegraph::PinDirection direction) const noexcept {
    const GraphNodeElement* dot = RerouteDot(node);
    if (dot == nullptr) {
        return {};
    }

    const GraphNodeContent& content = dot->Content();
    const GraphNodePinContent& pin =
        direction == nodegraph::PinDirection::Input ? content.inputs[0] : content.outputs[0];
    return GraphPinRef{node, pin.key, direction};
}

GraphCanvas::PinSlot GraphCanvas::ResolveRerouteSource(Guid reroute) const noexcept {
    Guid node = reroute;
    // 재경유 고리는 문서 검증이 막는다. 검증 전 상태에서도 끝나게 노드 수만큼만 거스른다.
    for (usize step = 0; step < nodes_.Count(); ++step) {
        const NodeEntry* entry = nodes_.Find(node);
        if (entry == nullptr || entry->edgesIn.IsEmpty()) {
            return {};
        }

        const GraphPinRef source = EdgeEndPin(entry->edgesIn[0], nodegraph::PinDirection::Output);
        if (RerouteDot(source.node) == nullptr) {
            return FindPinSlot(source);
        }

        node = source.node;
    }

    return {};
}

Result<void> GraphCanvas::CollectEmphasisPins(const GraphPinRef& pin,
                                              Array<GraphPinRef>& out) const noexcept {
    out.Clear();
    bool connected = false;
    // 재경유 점이면 들어오는 쪽과 나가는 쪽을 모두 따라간다.
    const Optional<GraphPinRef> twin = ReroutePin(pin.node, OppositePinDirection(pin.direction));
    for (const Optional<GraphPinRef>& start : {Optional<GraphPinRef>(pin), twin}) {
        if (!start) {
            continue;
        }

        if (auto pushed = out.TryPushBack(*start); !pushed) {
            return pushed;
        }
    }

    // 간선 건너편이 재경유면 그 너머의 핀도 담는다. 나가는 쪽은 나가는 쪽으로만, 들어오는 쪽은
    // 들어오는 쪽으로만 간다(UE FHoverPinHelper).
    for (usize at = 0; at < out.Size(); ++at) {
        const GraphPinRef current = out[at];
        const NodeEntry* entry = nodes_.Find(current.node);
        if (entry == nullptr) {
            continue;
        }

        const bool output = current.direction == nodegraph::PinDirection::Output;
        for (const nodegraph::GraphEdge& edge : output ? entry->edgesOut : entry->edgesIn) {
            if (!(EdgeEndPin(edge, current.direction) == current)) {
                continue;
            }

            connected = true;
            const Optional<GraphPinRef> next = ReroutePin(
                EdgeEndPin(edge, OppositePinDirection(current.direction)).node, current.direction);
            if (!next || ContainsPin(out.View(), *next)) {
                continue;
            }

            if (auto pushed = out.TryPushBack(*next); !pushed) {
                return pushed;
            }
        }
    }

    if (!connected) {
        out.Clear();
    }

    return Result<void>::Success();
}

Optional<float> GraphCanvas::AverageEndpointX(Span<const nodegraph::GraphEdge> edges,
                                              nodegraph::PinDirection side) const noexcept {
    float sum = 0.0f;
    usize count = 0;
    for (const nodegraph::GraphEdge& edge : edges) {
        if (const Optional<Vec2> endpoint = PinGraphEndpoint(EdgeEndPin(edge, side))) {
            sum += endpoint->x;
            ++count;
        }
    }

    return count > 0 ? Optional<float>(sum / static_cast<float>(count)) : Optional<float>();
}

bool GraphCanvas::PlaceReroute(Guid node) noexcept {
    NodeEntry* entry = nodes_.Find(node);
    if (entry == nullptr) {
        return false;
    }

    const bool before = entry->rerouteReversed;
    entry->rerouteReversed = false;
    const Optional<GraphPinRef> pin = ReroutePin(node, nodegraph::PinDirection::Output);
    if (const Optional<Vec2> center = pin ? PinGraphEndpoint(*pin) : Optional<Vec2>()) {
        const Optional<float> left =
            AverageEndpointX(entry->edgesIn.View(), nodegraph::PinDirection::Output);
        const Optional<float> right =
            AverageEndpointX(entry->edgesOut.View(), nodegraph::PinDirection::Input);
        // 한쪽만 이어졌으면 없는 쪽을 점의 자리로 본다.
        entry->rerouteReversed = right.ValueOr(center->x) < left.ValueOr(center->x);
    }

    return entry->rerouteReversed != before;
}

bool GraphCanvas::RerouteReversed(Guid node) const noexcept {
    const NodeEntry* entry = nodes_.Find(node);
    return entry != nullptr && entry->rerouteReversed;
}

bool GraphCanvas::UpdateRerouteStart(Vec2 local, const GraphHit& hit) noexcept {
    if (!connectReroute_ || connectPins_.Size() != 1) {
        return false;
    }

    nodegraph::PinDirection direction = view_.PanelToGraph(local).x >= connectOrigin_.x
                                            ? nodegraph::PinDirection::Output
                                            : nodegraph::PinDirection::Input;
    // 여느 핀 위면 그 핀에 이을 수 있는 쪽이다. 다른 재경유나 테두리 노드 위면 끄는 쪽 그대로다.
    if (hit.kind == GraphHitKind::Pin && RerouteDot(hit.node) == nullptr &&
        BorderNode(hit.node) == nullptr) {
        direction = OppositePinDirection(hit.direction);
    }

    const Optional<GraphPinRef> start = ReroutePin(*connectReroute_, direction);
    if (!start || connectPins_[0] == *start) {
        return false;
    }

    connectPins_[0] = *start;
    return true;
}

Optional<GraphPinRef> GraphCanvas::ResolveConnectTarget(const GraphHit& hit) const noexcept {
    // 테두리 노드는 어디에 놓아도 상대 핀이다. 시작한 노드 위는 시작 핀이라 판정도 글도 없다
    // (GD-V168).
    if (!connectPins_.IsEmpty() && BorderNode(hit.node) != nullptr) {
        for (const GraphPinRef& start : connectPins_) {
            if (start.node == hit.node) {
                return start;
            }
        }

        return BorderPin(hit.node, OppositePinDirection(connectPins_[0].direction));
    }

    if (hit.kind != GraphHitKind::Pin) {
        return {};
    }

    const GraphPinRef pin{hit.node, hit.pin, hit.direction};
    if (connectPins_.IsEmpty() || RerouteDot(hit.node) == nullptr) {
        return pin;
    }

    for (const GraphPinRef& start : connectPins_) {
        if (start.node == hit.node) {
            return start;
        }
    }

    return ReroutePin(hit.node, OppositePinDirection(connectPins_[0].direction));
}

bool GraphCanvas::ResolveMarkPins(const GraphPinRef& over, GraphPinRef& start,
                                  GraphPinRef& target) const noexcept {
    if (!markedPin_) {
        return false;
    }

    start = *markedPin_;
    target = over;
    const bool dotStart = RerouteDot(start.node) != nullptr;
    const bool dotTarget = RerouteDot(target.node) != nullptr;
    if (start == target || (dotStart && start.node == target.node)) {
        return false;
    }

    if (dotTarget) {
        target = *ReroutePin(target.node, OppositePinDirection(start.direction));
    } else if (dotStart) {
        start = *ReroutePin(start.node, OppositePinDirection(target.direction));
    }

    return true;
}

} // namespace rocks::editor
