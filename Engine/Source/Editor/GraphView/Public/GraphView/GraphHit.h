#pragma once

#include <Core/Optional.h>
#include <Core/Text/Name.h>
#include <GraphView/GraphNodeButton.h>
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
    AdvancedArrow,
    // 제목의 본문 접는 화살표다(11.4.17절 — 나머지는 AdvancedArrow와 같다).
    BodyArrow,
    // 제목의 눈 단추다(11.4.17절 GD-V144 — 나머지는 BodyArrow와 같다).
    PreviewButton,
    // 편집기가 둔 단추다(11.4.18절 — 나머지는 BodyArrow와 같다).
    AddInputButton,
    AddOutputButton,
    MenuButton,
    // 주석 상자의 제목이나 가장자리다(11.4.12절 GD-V91 — 몸통은 적중이 없다).
    Comment,
    // 화살표의 끝이다(11.4.23절 GD-V173). 노드 밖이고, 겹친 주석과 연결선보다 앞선다.
    ArrowEnd
};

// 주석 상자의 자리다(UE SGraphNodeResizable EResizableWindowZone). 제목은 고르고 옮기고, 여덟
// 가장자리는 크기를 바꾼다.
enum class GraphCommentZone : uint8 {
    None,
    Title,
    Left,
    Right,
    Top,
    Bottom,
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight
};

// 노드 핀 하나를 가리킨다(같은 키가 입력·출력 양쪽에 있을 수 있어 방향을 함께 쥔다).
struct GraphPinRef {
    Guid node;
    Name pin;
    nodegraph::PinDirection direction = nodegraph::PinDirection::Input;

    bool operator==(const GraphPinRef&) const noexcept = default;
};

// 두 노드를 잇는 화살표의 한쪽 끝이다(11.4.23절 GD-V170 — 화살표는 두 노드 사이에 하나다).
struct GraphArrowEnd {
    Guid from;
    Guid to;
    // 위에 연결 노드가 있는 화살표다.
    bool linked = false;
    // 도착 쪽(화살촉)이다. 거짓이면 출발 쪽이다.
    bool head = true;

    bool operator==(const GraphArrowEnd&) const noexcept = default;
};

// 적중이 노드의 단추면 그 단추다.
constexpr Optional<GraphNodeButton> ButtonOfHit(GraphHitKind kind) noexcept {
    if (kind == GraphHitKind::AdvancedArrow) {
        return GraphNodeButton::AdvancedPins;
    }

    if (kind == GraphHitKind::BodyArrow) {
        return GraphNodeButton::Body;
    }

    if (kind == GraphHitKind::PreviewButton) {
        return GraphNodeButton::Preview;
    }

    if (kind == GraphHitKind::AddInputButton) {
        return GraphNodeButton::AddInput;
    }

    if (kind == GraphHitKind::AddOutputButton) {
        return GraphNodeButton::AddOutput;
    }

    if (kind == GraphHitKind::MenuButton) {
        return GraphNodeButton::Menu;
    }

    return {};
}

// 두 간선의 양 끝(노드·핀)이 같은지다(순번 order는 보지 않는다 — 같은 두 핀 사이 간선은 하나다).
// 연결선 표·hover 연결선 비교에 쓴다.
inline bool SameGraphEdgeEnds(const nodegraph::GraphEdge& left,
                              const nodegraph::GraphEdge& right) noexcept {
    return left.fromNode == right.fromNode && left.fromPin == right.fromPin &&
           left.toNode == right.toNode && left.toPin == right.toPin;
}

// 캔버스 적중 결과다(GraphCanvas::HitTestGraph). Node·Pin·단추면 node, Pin이면
// pin·direction, Wire면 edge와 direction(커서에 가장 가까운 선 위 점이 더 가까운 끝 — 출력 끝이면
// Output, 같으면 Output, NG5d2 GD-V40), Comment면 comment·zone, ArrowEnd면 arrow가
// 뜻이 있다.
struct GraphHit {
    GraphHitKind kind = GraphHitKind::None;
    Guid node;
    Name pin;
    nodegraph::PinDirection direction = nodegraph::PinDirection::Input;
    nodegraph::GraphEdge edge;
    Guid comment;
    GraphCommentZone zone = GraphCommentZone::None;
    GraphArrowEnd arrow;
};

} // namespace rocks::editor
