#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <GraphView/GraphNodeControls.h>
#include <GraphView/GraphNodeForm.h>
#include <GraphView/GraphNodeInnerPins.h>
#include <GraphView/GraphNodePinValue.h>
#include <GraphView/GraphNodePresentation.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

// 노드 기본 시각의 핀 줄 하나다(Docs/Design/NodeGraph 11.4절 NG5b — 읽기 잡기 동안 복사한 값).
struct GraphNodePinContent {
    Name key;
    nodegraph::PinDirection direction = nodegraph::PinDirection::Input;
    nodegraph::PinKind kind = nodegraph::PinKind::Data;
    nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
    LinearColor color;
    // 표시 이름이다(빈 Text면 이름 없음 — 흐름 핀).
    Text name;
    bool connected = false;
    // 서술에 없는 핀(retainedPins·간선 끝)이다(빨강).
    bool orphan = false;
    // 종류의 통과 쌍(NodeTypeDescriptor::passThrough)에 든 핀이다. 비활성 노드에서도 이 핀에 닿은
    // 연결선은 흐리게 하지 않는다(UE BlueprintConnectionDrawingPolicy — 11.4절 NG5b2).
    bool passThrough = false;
    // 지금 쓰이지 않는 핀이다(GraphPinPresentation::inactive — 그림·이름·연결선이 흐리다).
    bool inactive = false;
    // 핀 위에 머물 때의 글이다(GraphPinPresentation::toolTip).
    Text toolTip;
    // 값 편집기다(입력 Data 핀이고 연결이 없을 때만 — 11.4.7절 GD-V52, kind None이면 없음).
    GraphNodePinValue value;
    // 안쪽 핀의 수와 값이다(11.4.19절 — 없으면 0).
    uint32 innerCount = 0;
    float innerValues[MaxGraphInnerPins] = {0.0f, 0.0f, 0.0f, 0.0f};
};

// 연결이 있는데 숨긴 핀이다(GraphPinPresentation::hidden). 이름은 상대 핀의 연결 메뉴가 쓴다.
struct GraphHiddenPin {
    Name key;
    Text name;
};

// 노드 핀 목록 문제다.
enum class GraphNodeIssue : uint8 {
    None,
    // 등록되지 않은 종류(자리 노드 — GD14)다.
    UnknownType,
    // 알려진 종류인데 핀 목록을 계산하지 못했다(CollectPins 오류 — pinsError).
    PinsFailed
};

// 노드 하나의 그릴 내용이다(BuildGraphNodeContent가 채운다). 문서·서술을 가리키지 않으므로 읽기
// 잡기보다 오래 쥘 수 있다.
struct GraphNodeContent {
    explicit GraphNodeContent(Allocator& allocator) noexcept
        : inputs(allocator), outputs(allocator), hiddenInputs(allocator), hiddenOutputs(allocator),
          innerLinks(allocator) {
    }

    Guid node;
    Name type;
    // 제목이다. 재경유 점은 그리지 않지만 찾기·연결 메뉴가 쓴다.
    Text title;
    // 제목 아래의 설명 줄이다(nodegraph::GraphNodeTitle::details, 비면 없음). 그래프 화면만 보인다.
    Text titleDetails;
    LinearColor titleColor;
    // 점으로 그리는 재경유인지다(11.4.15절 GD-V121 — 입력 하나와 출력 하나를 갖는다).
    bool reroute = false;
    // 보이는 꼴이다(11.4.23절 GD-V167). 등록한 꼴을 쓸 수 없는 노드는 상자다.
    GraphNodeForm form = GraphNodeForm::Box;
    // 핀의 수가 등록한 꼴과 맞지 않아 상자로 보인다. 캔버스가 노드마다 한 번 알린다.
    bool formMismatch = false;
    // 테두리 노드의 모서리다(GraphNodeShape::cornerRadius).
    float cornerRadius = 0.0f;
    // 아이콘과 그 밖에 노드마다 다른 모양이다. 상자면 쓰지 않는다.
    GraphNodePresentation presentation;
    Array<GraphNodePinContent> inputs;
    Array<GraphNodePinContent> outputs;
    // 연결이 있는데 숨긴 핀이다. 이 핀의 연결선은 그리지 않는다.
    Array<GraphHiddenPin> hiddenInputs;
    Array<GraphHiddenPin> hiddenOutputs;
    // 안쪽 핀 사이의 연결이다. 고칠 수 있는지는 innerEditable이다(읽기 전용이면 거짓).
    Array<GraphInnerLink> innerLinks;
    bool innerEditable = false;
    // 비활성 노드처럼 흐리게 그린다.
    bool disabled = false;
    // 맨 아래에 "Disabled" 띠를 둔다. 노드를 끈 것이 아니라 편집기가 흐리게 했으면 없다.
    bool disabledBanner = false;
    GraphNodeIssue issue = GraphNodeIssue::None;
    // PinsFailed의 원인이다.
    ErrorCode pinsError = ErrorCode::None;
    // 자리 노드·핀 목록 실패의 종류 Name 원문이다(오류 줄).
    Text typeText;
    // 고급 화살표 줄을 둘지와 펼침 상태다.
    bool advancedArrow = false;
    bool showAdvanced = false;
    // 도메인 본문이다(11.4.17절 — GraphNodeBodySource). bodyArrow면 제목에 접는 화살표가 있고,
    // bodyShown이면 펼쳐서 bodySize만큼 자리를 둔다.
    bool bodyArrow = false;
    // 본문 화살표 옆에 눈 단추가 있다(GD-V144).
    bool previewButton = false;
    bool bodyShown = false;
    // 편집기가 둔 단추다(11.4.18절 — 읽기 전용이면 없다).
    GraphNodeControlSet controls;
    // 본문을 그래프가 바뀔 때마다 다시 만들지다(NodeLayout::bodyLive — 본문이 없는 노드는 거짓).
    bool bodyLive = false;
    Vec2 bodySize{};
    // 실행 칸의 크기다(11.4.24절 — GraphNodeLiveContentSource). 0이면 없다.
    Vec2 liveSize{};
    // 말풍선이다(NodeLayout::bubble·bubbleVisible).
    Text bubble;
    bool bubbleVisible = false;
    // 도메인 진단 표지다(가장 높은 심각도 — Info는 표지 없음).
    bool marked = false;
    nodegraph::GraphDiagnosticSeverity markSeverity = nodegraph::GraphDiagnosticSeverity::Info;
    Text markMessage;
    // 하위 그래프들 안의 진단 수와 가장 높은 심각도다(0이면 표시 없음). 자기 표지와 따로 보인다.
    uint32 nestedIssueCount = 0;
    nodegraph::GraphDiagnosticSeverity nestedIssueSeverity =
        nodegraph::GraphDiagnosticSeverity::Info;

    // 제목을 보이는 꼴인가다. 재경유 점과 연결 노드는 그림만 있다.
    bool ShowsTitle() const noexcept {
        return !reroute && form != GraphNodeForm::Link;
    }
};

} // namespace rocks::editor
