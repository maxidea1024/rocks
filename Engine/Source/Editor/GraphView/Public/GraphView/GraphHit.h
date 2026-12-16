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
    Wire,
    // 노드의 고급 핀 화살표 줄이다(11.4.11절 ME0c — 클릭이 펼치기·접기, 문맥 메뉴·hover 테두리는
    // 노드와 같다).
    AdvancedArrow
};

// 노드 핀 하나를 가리킨다(같은 키가 입력·출력 양쪽에 있을 수 있어 방향을 함께 쥔다).
struct GraphPinRef {
    Guid node;
    Name pin;
    nodegraph::PinDirection direction = nodegraph::PinDirection::Input;

    bool operator==(const GraphPinRef&) const noexcept = default;
};

// 두 간선의 양 끝(노드·핀)이 같은지다(순번 order는 보지 않는다 — 같은 두 핀 사이 간선은 하나다).
// 연결선 표·hover 연결선 비교에 쓴다.
inline bool SameGraphEdgeEnds(const nodegraph::GraphEdge& left,
                              const nodegraph::GraphEdge& right) noexcept {
    return left.fromNode == right.fromNode && left.fromPin == right.fromPin &&
           left.toNode == right.toNode && left.toPin == right.toPin;
}

// 캔버스 적중 결과다(GraphCanvas::HitTestGraph). Node·Pin·AdvancedArrow면 node, Pin이면
// pin·direction, Wire면 edge와 direction(커서에 가장 가까운 선 위 점이 더 가까운 끝 — 출력 끝이면
// Output, 같으면 Output, NG5d2 GD-V40)이 뜻이 있다.
struct GraphHit {
    GraphHitKind kind = GraphHitKind::None;
    Guid node;
    Name pin;
    nodegraph::PinDirection direction = nodegraph::PinDirection::Input;
    nodegraph::GraphEdge edge;
};

} // namespace rocks::editor
