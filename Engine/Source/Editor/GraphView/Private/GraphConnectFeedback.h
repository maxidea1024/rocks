#pragma once

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphConnectCheck.h>
#include <NodeGraph/GraphSchema.h>

// 연결 drag 피드백 줄 고르기다(Docs/Design/NodeGraph 11.4절 NG5d GD-V28 — UE
// FDragConnection::HoverTargetChanged). 글꼴 없이 시험하도록 문구는 열거값으로 고르고 Text·아이콘은
// 따로 푼다. 도메인 거부 사유(schema ConnectReasonMessage — NG5e GD-V50)는 그 문구를 Text 원문으로
// 쥔다.
namespace rocks::editor {

// 피드백 줄 하나의 문구다.
enum class GraphConnectMessage : uint8 {
    // Make — "Connect".
    Connect,
    // MakeReplacingInput — "Replace existing input connections".
    ReplaceInput,
    // MakeReplacingOutput — "Replace existing output connections".
    ReplaceOutput,
    // MakeReplacingBoth — "Replace existing connections".
    ReplaceBoth,
    // MakeWithConversion — "Connect through a conversion node".
    Conversion,
    // MakeWithConversion이고 입력 핀이 차 있다 — "Replace existing input connections through a
    // conversion node".
    ConversionReplacing,
    // Deny이고 두 핀이 같은 노드다 — "Both pins are on the same node".
    SameNode,
    // Deny이고 기본 판정 조건(종류·타입)이 어긋난다 — "Pin types are not compatible".
    Incompatible,
    // Deny이고 기본 판정 조건은 맞는다(도메인 규칙) — "Cannot connect these pins".
    Denied,
    // 막힘 SameDirection — "Directions are not compatible".
    SameDirection,
    // 막힘 EdgeExists — "Already connected".
    AlreadyConnected,
    // 막힘 RerouteCycle — "Would create a reroute loop".
    RerouteLoop,
    // 막힘 EdgeLimit — "The pin accepts no more connections".
    EdgeLimit,
    // 막힘 ConversionInvalid — "The conversion node type is not usable".
    ConversionInvalid,
    // 막힘 SinglePerDocument — "The conversion node already exists in this document".
    ConversionExists,
    // 막힘 GraphFull — "The graph is full".
    GraphFull,
    // 대상 핀 없음·새 노드를 놓을 수 있음(drop 처리기 또는 노드 생성 메뉴) — "Place a new node.".
    PlaceNode,
    // Deny이고 schema가 사유 문구를 준다(GD-V50 — 문구는 GraphConnectLine::text).
    DomainReason,
    // 화살표의 끝을 옮길 수 있다(11.4.23절 GD-V173) — "Move connection". 여럿이면 줄의 글이 수를
    // 적는다.
    Relink,
    // 이을 수는 있지만 옮기는 연결의 종류로는 안 된다 — "This connection cannot go there".
    RelinkMismatch,
    // 옮기는 것이 아닌 연결이 끊긴다 — "Would break another connection".
    RelinkBreaksOthers
};

// 피드백 줄 하나다. text는 표시 문구다(DomainReason이면 schema 문구 원문, 아니면
// ConnectMessageText). reasonCode는 DomainReason의 사유 번호다(그 밖은 0 — 같은 사유는 한 줄).
struct GraphConnectLine {
    GraphConnectMessage message = GraphConnectMessage::Connect;
    uint32 reasonCode = 0;
    Text text;
};

// 피드백 줄의 아이콘 종류다(캔버스가 SVG·tint로 푼다).
enum class GraphConnectIcon : uint8 {
    // 성공(초록 원 안 체크 — Common/Success).
    Allowed,
    // 변환 노드를 거침(파랑 — GraphView/ConnectConversion).
    Conversion,
    // 거부(빨강 원 안 × — Common/Error).
    Denied,
    // 새 노드(전경색 — GraphView/PlaceNode).
    PlaceNode
};

// 판정 하나의 문구다(MissingEnd면 줄이 없어 비었다).
Optional<GraphConnectMessage> ConnectMessageFor(const nodegraph::ConnectCheck& check) noexcept;
GraphConnectIcon ConnectMessageIcon(GraphConnectMessage message) noexcept;
// 표시 문구다(Loc 키 GraphView.ConnectFeedback.*).
Text ConnectMessageText(GraphConnectMessage message) noexcept;

// 피드백 줄을 out에 만든다. 대상 핀이 있으면(hasTarget) 판정마다 문구(같은 문구는 한 줄 — 처음 나온
// 순서), 없으면 새 노드를 놓을 수 있을 때(placeNode) PlaceNode 한 줄, 아니면 빈 목록이다. schema가
// 있으면 같은 노드가 아닌 Deny의 reasonCode를 ConnectReasonMessage로 풀어 문구가 있으면
// DomainReason 줄로 보인다(같은 사유 번호는 한 줄). 오류: 할당 실패(out은 비운 채다).
Result<void> BuildConnectFeedback(Span<const nodegraph::ConnectCheck> checks, bool hasTarget,
                                  bool placeNode, const nodegraph::GraphSchema* schema,
                                  Array<GraphConnectLine>& out) noexcept;

} // namespace rocks::editor
