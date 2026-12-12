#pragma once

#include <Core/Text/Name.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

// 캔버스 적중 결과 종류다(Docs/Design/NodeGraph 11.4절 NG5b 적중).
enum class GraphHitKind : uint8 {
    None,
    Node,
    Pin,
    // 연결선이다(NG5b2).
    Wire
};

// 노드 핀 하나를 가리킨다(같은 키가 입력·출력 양쪽에 있을 수 있어 방향을 함께 쥔다).
struct GraphPinRef {
    Guid node;
    Name pin;
    nodegraph::PinDirection direction = nodegraph::PinDirection::Input;

    bool operator==(const GraphPinRef&) const noexcept = default;
};

// 캔버스 적중 결과다(GraphCanvas::HitTestGraph). Node·Pin이면 node, Pin이면 pin·direction,
// Wire면 edge가 뜻이 있다.
struct GraphHit {
    GraphHitKind kind = GraphHitKind::None;
    Guid node;
    Name pin;
    nodegraph::PinDirection direction = nodegraph::PinDirection::Input;
    nodegraph::GraphEdge edge;
};

} // namespace rocks::editor
