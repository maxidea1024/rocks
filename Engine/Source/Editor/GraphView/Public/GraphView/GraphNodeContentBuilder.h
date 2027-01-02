#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <GraphView/GraphNodeBodySource.h>
#include <GraphView/GraphNodeContent.h>
#include <GraphView/GraphNodeInnerPins.h>
#include <GraphView/GraphNodeLiveContentSource.h>
#include <GraphView/GraphPinPresenter.h>
#include <GraphView/GraphPinVisibility.h>
#include <GraphView/GraphVisualRegistry.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

// 노드 내용 만들기 입력이다. 참조는 호출 동안만 쓴다.
struct GraphNodeContentInput {
    const nodegraph::GraphReadView& view;
    const nodegraph::Graph& graph;
    const nodegraph::GraphNode& node;
    // 노드 배치다(없으면 기본 — 펼침·말풍선 없음).
    const nodegraph::NodeLayout* layout = nullptr;
    const GraphVisualRegistry& visuals;
    GraphPinVisibility visibility = GraphPinVisibility::All;
    // 노드로 들어오는·나가는 간선이다(캔버스 인접 표).
    Span<const nodegraph::GraphEdge> edgesIn;
    Span<const nodegraph::GraphEdge> edgesOut;
    // 도메인 진단 표지다(가장 높은 심각도와 그 문구 — Info면 표지 없음).
    nodegraph::GraphDiagnosticSeverity markSeverity = nodegraph::GraphDiagnosticSeverity::Info;
    StringView markMessage;
    // 읽기 전용 모델인지다(값 편집기를 보이되 끈다 — 11.4.7절 GD-V52).
    bool readOnly = false;
    // 핀 모양을 정하는 편집기 처리기다(없으면 모두 보통 모양).
    const GraphPinPresenter* presenter = nullptr;
    // 노드 본문을 주는 편집기 처리기다(없으면 본문도 화살표도 없다).
    const GraphNodeBodySource* bodies = nullptr;
    // 본문을 가질 수 있는 노드에 눈 단추를 둘지다.
    bool previewsNodes = false;
    // 편집기가 쓰이지 않는다고 한 노드다(GraphCanvas::SetUnusedNodes).
    bool unused = false;
    // 노드에 단추를 두는 편집기 처리기다(없으면 단추도 없다).
    const GraphNodeControls* controls = nullptr;
    // 핀 안의 성분을 잇는 편집기 처리기다(없으면 안쪽 핀도 없다).
    const GraphNodeInnerPins* innerPins = nullptr;
    // 노드가 가진 하위 그래프들 안의 진단 수와 가장 높은 심각도다(0이면 표시 없음 — GD-V159).
    uint32 nestedIssueCount = 0;
    nodegraph::GraphDiagnosticSeverity nestedIssueSeverity =
        nodegraph::GraphDiagnosticSeverity::Info;
    // 실행 칸을 주는 편집기 처리기다(없으면 실행 칸도 없다).
    const GraphNodeLiveContentSource* liveContents = nullptr;
    // 접힌 노드의 제목, 곧 접은 그래프의 이름이다(비면 종류의 이름).
    StringView graphTitle{};
};

// node의 실행 칸의 크기다. 쓸 수 없는 크기(비유한 값, 0 이하)나 실행 칸을 둘 수 없는 내용(재경유
// 점, 테두리 노드, 연결 노드, 핀 목록을 모르는 노드)이면 0이다. content는 꼴만 본다.
ROCKS_GRAPHVIEW_API Vec2 ReadGraphNodeLiveSize(const GraphNodeLiveContentSource& source,
                                               const nodegraph::GraphNode& node,
                                               const GraphNodeContent& content) noexcept;

// 노드 하나의 그릴 내용을 만든다(Docs/Design/NodeGraph 11.4절 NG5b "보일 핀"). 핀 순서는 서술 핀
// 목록 순서이고, 고급 핀은 펼침이 꺼져 있으면 연결 없는 것만 숨기며, 핀 표시 방식(흐름 핀은 늘
// 보임)을 적용한다. 서술에 없는 고아 핀(간선 끝·retainedPins)은 그 방향 끝에 키 순으로 빨강으로
// 붙인다. 등록되지 않은 종류(자리 노드)와 핀 목록 계산 실패(issue·pinsError)는 간선 끝·
// retainedPins로 핀 줄을 만들고 제목이 빨강이다 — 실패 로그는 부른 쪽이 노드마다 한 번 남긴다.
// 제목은 서술 menu.displayName(비면 종류 Name 원문), 핀 이름은 displayName(비면 데이터 핀은 키
// 원문, 흐름 핀은 이름 없음)이다. presenter가 있으면 서술 핀마다 모양을 물어 숨길 핀을 빼고(연결이
// 있으면 hiddenInputs·hiddenOutputs에 적는다) 흐림·이름(없음도 정한다)·툴팁을 쓴다. 흐린 핀은 값
// 편집기가 없다.
//
// 본문(11.4.17절)은 bodies가 있다고 답한 노드만 갖는다. 접힘은 배치를 따르고, 배치가 없으면 접혀
// 있다.
//
// 실행 칸(11.4.24절)은 liveContents가 유한하고 0보다 큰 크기를 준 상자 노드만 갖는다. 재경유 점과
// 핀 목록을 모르는 노드는 묻지 않는다.
//
// 안쪽 핀(11.4.19절)은 innerPins가 답한 핀 가운데 보이는 것에만 붙는다. 읽지 못하면 Warning을
// 남기고 안쪽 핀 없이 만든다.
//
// 재경유(Graph.Reroute)는 reroute가 참이고 핀 이름이 없다(11.4.15절 GD-V121). 고아 핀이 남았으면
// 여느 노드로 만든다 — 점 하나로는 그 핀을 보일 수 없다.
//
// 꼴(11.4.23절)은 visuals에 등록한 것이다. 테두리 노드와 연결 노드는 핀을 모두 갖되 이름과 값
// 편집기, 고급 핀의 화살표, 본문, 단추, 안쪽 핀이 없다. 핀의 수가 꼴과 맞지 않거나 고아 핀이
// 남았으면 상자로 만들고 formMismatch를 세운다. 연결 노드는 두 끝에 간선이 하나씩 있고 그 끝이
// 연결 노드가 아닐 때만이다. 어긋난 것은 상자로 만들어 손으로 고칠 수 있게 한다.
//
// 핀 값(11.4.7절 NG5e2 GD-V51·GD-V52): 연결 없는 입력 Data 핀(정책 Hidden 아님)은 도메인 schema의
// DescribePinValue로 편집기 kind를 정하고, 저장 값이 있으면 DecodePinValue로 읽는다(실패면
// corrupt와 기본값, error CorruptData). 고아 입력 핀은 저장 값이 있을 때만 lastType으로 서술해 읽기
// 전용으로 둔다. 편집 가능은 정책 Editable이고 읽기 전용 모델이 아닐 때다.
//
// 사용 예:
//   GraphNodeContent content(allocator);
//   auto built = BuildGraphNodeContent(allocator, {.view = view, .graph = graph, .node = node,
//                                                  .visuals = visuals}, content);
//
// 오류: Name 원문을 읽지 못함(NamePool 오류), 할당 실패. 실패하면 out은 일부만 채워져 있다.
ROCKS_GRAPHVIEW_API Result<void> BuildGraphNodeContent(Allocator& allocator,
                                                       const GraphNodeContentInput& input,
                                                       GraphNodeContent& out) noexcept;

} // namespace rocks::editor
