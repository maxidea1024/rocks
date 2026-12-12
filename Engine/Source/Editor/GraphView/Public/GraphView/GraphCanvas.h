#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <GraphView/GraphCanvasStyle.h>
#include <GraphView/GraphGrid.h>
#include <GraphView/GraphHit.h>
#include <GraphView/GraphNodeStyle.h>
#include <GraphView/GraphPinVisibility.h>
#include <GraphView/GraphViewModel.h>
#include <GraphView/GraphViewStates.h>
#include <GraphView/GraphViewTransform.h>
#include <GraphView/GraphVisualRegistry.h>
#include <GraphView/GraphWireLook.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class GraphNodeElement;
class GraphNodeLayer;
class GraphWireLayer;

// 그래프 캔버스다(Docs/Design/NodeGraph 11.4절 NG5a — UE SNodePanel·SGraphPanel의 배경·이동·확대).
// 모델(GraphViewModel)의 그래프 하나를 보인다: 배경 채움과 격자(패널 좌표 — GD-V5·GD-V6), 오른쪽
// 버튼 끌기 pan(capture·커서 잠금 — GD-V4), 휠 확대(커서 점 고정, Ctrl로 1:1 위 — GD-V3), 전체
// 보기. 그래프를 바꾸면 그래프별 보기 상태(GraphViewStates)를 저장하고 꺼낸다(처음이면 크기가
// 정해진 뒤 전체 보기). 지금 그래프가 문서에서 사라지면 부모 또는 주 그래프로 돌아간다.
//
// 오른쪽 버튼을 움직임 문턱(PointerDragThreshold, 창 px) 안에서 떼면 문맥 메뉴 요청
// (SetOnContextMenu — NG5e 노드 메뉴)이다. 끈 뒤 떼면 커서를 누른 그래프 점의 지금 자리(패널 안으로
// 자름)에 둔다(UE SoftwareCursorPosition).
//
// 노드(NG5b): 지금 그래프의 노드마다 GraphNodeElement를 노드 층에 둔다(GD-V17). 통지 콜백은 바뀐
// 노드만 모으고 다음 배치에서 읽기 한 번으로 그 노드만 다시 채운다(GD15 — 처음·그래프 전환·Reload·
// 등록표 변경·Set* 호출은 전부 다시 만든다). 적중은 위에 그린 노드부터 핀 위젯 상자(MediumDetail
// 이상) → 노드 상자 → 연결선(노드 밖에서만) → 없음이다(HitTestGraph).
//
// 연결선(NG5b2): 지금 그래프의 간선마다 연결선 표 한 줄을 노드 층 아래 연결선 층에 둔다(GD-V17).
// 끝점은 배치에서 노드 측정 상자로 정하고(패널 좌표 — GD-V6), 모양(색·두께)은 끝 노드를 채울 때
// 정한다. hover 핀(연결 있음)이나 hover 연결선이 있으면 닿은 선을 강조하고 나머지를 흐린다(GD-V15).
//
// 수명: 모델 구독을 쥐고, 소멸·SetModel에서 뗀다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto canvas = SharedPtr<GraphCanvas>::TryMake(allocator, allocator, shaper);
//   (void)canvas.Value()->SetModel(model);
//   canvas.Value()->SetOnViewChanged(GraphCanvas::ViewChangedHandler::CreateLambda(
//       [](const GraphViewTransform& view) noexcept { UpdateZoomLabel(view); }));
class ROCKS_GRAPHVIEW_API GraphCanvas final : public ui::Element, private GraphViewModelListener {
    ROCKS_UI_ELEMENT(GraphCanvas, Element)

public:
    using ViewChangedHandler = Delegate<void(const GraphViewTransform&)>;
    // 문맥 메뉴 요청이다(인자는 누른 자리의 그래프 좌표).
    using ContextMenuHandler = Delegate<void(Vec2)>;

    // shaper는 노드 레이블 셰이핑에 쓴다(null이면 노드 글자를 만들지 못해 Warning 로그다).
    GraphCanvas(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~GraphCanvas() noexcept override;

    // 보일 모델을 둔다(null이면 비운다). 보기 상태를 비우고 주 그래프를 보인다(크기가 정해지면
    // 전체 보기). 오류: 구독 실패(할당 — 모델은 비운 채다).
    Result<void> SetModel(const SharedPtr<GraphViewModel>& model) noexcept;

    const SharedPtr<GraphViewModel>& Model() const noexcept {
        return model_;
    }

    // 보일 그래프를 바꾼다(지금 보기를 저장하고 graph의 저장한 보기를 꺼낸다 — 없으면 전체 보기).
    // 오류: 모델 없음 NotReady, 읽기 오류, 문서에 graph가 없음 NotFound, 할당 실패.
    Result<void> SetGraph(Guid graph) noexcept;

    Guid Graph() const noexcept {
        return graph_;
    }

    const GraphViewTransform& View() const noexcept {
        return view_;
    }

    // 보기를 바꾼다(OnViewChanged를 부른다). 대기 중인 첫 전체 보기는 취소된다.
    void SetView(const GraphViewTransform& view) noexcept;

    // 지금 그래프의 노드·주석 상자 전체가 보이게 한다(UE ZoomToFit — 선택 맞춤은 NG5c). 상자가
    // 없거나 크기가 아직 0이면 바꾸지 않고 거짓이다.
    bool FitAll() noexcept;

    void SetStyle(const GraphCanvasStyle& style) noexcept;

    const GraphCanvasStyle& Style() const noexcept {
        return style_;
    }

    // 보기 변경 알림이다. 첫 전체 보기는 배치(Arrange) 안에서 알린다 — 처리기는 이 캔버스를 다시
    // 배치하지 말고 표시만 갱신한다(다른 요소의 무효화는 된다).
    void SetOnViewChanged(ViewChangedHandler&& handler) noexcept;
    void SetOnContextMenu(ContextMenuHandler&& handler) noexcept;

    // 오른쪽 버튼 pan 중인지다.
    bool Panning() const noexcept {
        return panning_;
    }

    // 마지막 배치의 격자선이다(진단·시험 — 패널 좌표).
    Span<const GraphGridLine> GridLines() const noexcept {
        return gridLines_.View();
    }

    // 도메인 시각 등록표다(GD-V16 — null이면 공통 기본). 노드를 다음 배치에서 전부 다시 만든다.
    void SetVisuals(const SharedPtr<const GraphVisualRegistry>& visuals) noexcept;
    // 노드 모양 값이다. 노드를 전부 다시 만든다.
    void SetNodeStyle(const GraphNodeStyle& style) noexcept;

    const GraphNodeStyle& NodeStyle() const noexcept {
        return nodeStyle_;
    }

    // 핀 표시 방식이다(UE EPinVisibility). 노드를 전부 다시 만든다.
    void SetPinVisibility(GraphPinVisibility visibility) noexcept;

    // 도메인 진단 표지를 바꾼다(GD-V19 — 노드별 가장 높은 심각도와 그 첫 문구를 복사해 쥔다, 노드
    // 없는 진단은 버린다, Info는 표지가 없다). 노드를 전부 다시 만든다. 오류: 할당 실패(표지는 비운
    // 채다).
    //
    // 사용 예:
    //   (void)canvas->SetDiagnostics(validator.Diagnostics().View());
    Result<void> SetDiagnostics(Span<const nodegraph::GraphDiagnostic> diagnostics) noexcept;

    // 패널 좌표 점의 적중이다(위에 그린 노드부터 — 핀 위젯 상자는 MediumDetail 이상). 배치 전이면
    // 없음이다.
    GraphHit HitTestGraph(Vec2 panelPoint) const noexcept;
    // 핀의 연결선 끝점이다(패널 좌표 — 패널 밖 노드도 있다). 노드·핀이 없거나 측정 전이면 비었다.
    Optional<Vec2> PinEndpoint(const GraphPinRef& pin) const noexcept;
    // 노드의 측정 상자다(그래프 좌표, 말풍선 제외). 노드가 없거나 측정 전이면 비었다.
    Optional<Box2<float>> NodeBounds(Guid node) const noexcept;

    // capture 없는 이동으로 기억한 hover 핀이다(강조용 — 몸짓은 NG5c–NG5d).
    const Optional<GraphPinRef>& HoveredPin() const noexcept {
        return hoveredPin_;
    }

    // hover 연결선이다(노드 밖 연결선 위 — NG5b2).
    const Optional<nodegraph::GraphEdge>& HoveredWire() const noexcept {
        return hoveredWire_;
    }

    // 연결선 표 줄 수다(진단 — 지금 그래프 간선 수).
    usize WireCount() const noexcept;
    // edge 연결선의 마지막 그리기 모양(강조 적용 뒤)이다. 표에 없으면 비었다(화면 밖이면 마지막으로
    // 그린 모양).
    Optional<GraphWireLook> PaintedWireLook(const nodegraph::GraphEdge& edge) const noexcept;
    // 연결선 선분을 다시 나눈 횟수다(진단 — pan은 늘리지 않고 끝 노드 이동은 닿은 선만큼 늘린다).
    uint64 WireSegmentBuildCount() const noexcept;

    // 노드 Element 수와 찾기다(시험·진단).
    usize NodeElementCount() const noexcept;
    const GraphNodeElement* FindNodeElement(Guid node) const noexcept;
    // 그리기 순서 index번째 노드 Element다(그래프 노드 순서 — 범위 밖이면 null).
    const GraphNodeElement* NodeElementAt(usize index) const noexcept;

    // 노드를 전부 다시 만든 횟수다(증분 갱신 시험·진단).
    uint64 NodeRebuildCount() const noexcept {
        return nodeRebuildCount_;
    }

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(ui::PointerSource source, uint32 user,
                              uint32 pointer) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    // 노드 하나의 화면 상태다(인접 간선 — GD15, 다시 채움 판단용 배치 값).
    struct NodeEntry {
        explicit NodeEntry(Allocator& allocator) noexcept
            : edgesIn(allocator), edgesOut(allocator), bubble(allocator) {
        }

        SharedPtr<GraphNodeElement> element;
        Array<nodegraph::GraphEdge> edgesIn;
        Array<nodegraph::GraphEdge> edgesOut;
        bool showAdvanced = false;
        bool bubbleVisible = false;
        String bubble;
    };

    // 노드 하나의 진단 표지다(가장 높은 심각도와 그 첫 문구).
    struct DiagnosticMark {
        explicit DiagnosticMark(Allocator& allocator) noexcept : message(allocator) {
        }

        nodegraph::GraphDiagnosticSeverity severity = nodegraph::GraphDiagnosticSeverity::Info;
        String message;
    };

    // 통지에서 모은 간선 더하기·빼기다(다음 배치에서 인접 표에 차례로 반영 — order는 쓰지 않는다).
    struct PendingEdge {
        bool added = false;
        nodegraph::GraphEdge edge;
    };

    // 핀 하나의 노드 Element와 그 방향 핀 줄 번호다(node가 nullptr이면 없음).
    struct PinSlot {
        const GraphNodeElement* node = nullptr;
        usize index = 0;
    };

    void OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept override;
    void OnModelClosed() noexcept override;

    // 창 좌표 점의 로컬 좌표다(역변환이 없으면 비어 있다).
    Optional<Vec2> Local(Vec2 windowPoint) const noexcept;
    bool ControlDown(uint32 user) const noexcept;
    // 보기가 바뀌었다 — 다시 배치·그리고 알린다.
    void ViewChanged() noexcept;
    // 지금 그래프가 문서에 없으면 부모·주 그래프로 옮긴다(배치에서 — 통지 콜백 안에서 읽지 않는다).
    void ResolveGraph() noexcept;
    // size 패널에 지금 그래프 전체가 보이는 보기다(상자가 없으면 비었다).
    Optional<GraphViewTransform> ComputeFit(Vec2 size) noexcept;
    // 지금 그래프의 노드·주석 상자를 모은다(그래프 좌표).
    Result<void> CollectBoxes(Array<Box2<float>>& out) noexcept;

    // 노드를 다음 배치에서 전부 다시 만든다.
    void RequestNodeRebuild() noexcept;
    // 노드 하나를 다음 배치에서 다시 본다(flags는 cpp의 dirty 표지).
    void MarkNodeDirty(Guid node, uint8 flags) noexcept;
    // 모은 노드 변경을 반영한다(배치에서 — 읽기 한 번).
    void SyncNodes() noexcept;
    Result<void> RebuildNodes(const GraphViewRead& read, const nodegraph::Graph& graph) noexcept;
    Result<void> ApplyDirtyNodes(const GraphViewRead& read, const nodegraph::Graph& graph) noexcept;
    // 간선 하나의 더하기·빼기를 모은다(상한을 넘으면 전부 다시 만든다).
    void RecordEdge(const nodegraph::GraphChange& change, bool added) noexcept;
    // 모은 간선 더하기·빼기를 인접 표에 반영한다.
    Result<void> ApplyEdgeOps() noexcept;
    // 노드 하나를 다시 채운다. 내용 계산 실패(할당·NamePool)는 오류로 올려 전부 다시 만들게 하고,
    // 레이블 셰이핑 실패는 Warning 로그만 남긴다(내용·적중 id는 채워진 채다).
    Result<void> FillNode(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                          const nodegraph::GraphNode& node, const nodegraph::NodeLayout* layout,
                          NodeEntry& entry) noexcept;
    // hover 핀이 다시 채운 노드에 아직 보이는지 본다(사라졌으면 지운다).
    // hover 핀·연결선이 사라졌으면 지우고 강조 대상을 다시 정한다.
    void ValidateHover() noexcept;
    // hover 핀·연결선을 바꾸고 연결선 층 강조 대상을 정한다(핀은 연결이 있을 때만 — GD-V15).
    void SetHover(const Optional<GraphPinRef>& pin,
                  const Optional<nodegraph::GraphEdge>& wire) noexcept;
    PinSlot FindPinSlot(const GraphPinRef& pin) const noexcept;
    // 연결선 모양(색·두께)을 끝 노드 내용으로 다시 정한다(O(E)).
    void UpdateWireLooks() noexcept;
    // 연결선 끝점과 화면 안 여부를 정한다(노드 층 배치 뒤).
    void PlaceWires(Vec2 size) noexcept;
    void ClearNodes() noexcept;
    const GraphVisualRegistry& Visuals() const noexcept;
    // 노드가 지금 그래프의 몇 번째인지 맞춰 노드 층 자리를 정한다.
    usize LayerIndexFor(const nodegraph::Graph& graph, Guid node) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<GraphWireLayer> wireLayer_;
    SharedPtr<GraphNodeLayer> nodeLayer_;
    SharedPtr<const GraphVisualRegistry> visuals_;
    // visuals_가 없을 때 쓰는 빈 등록표다(공통 기본색).
    GraphVisualRegistry defaultVisuals_;
    GraphNodeStyle nodeStyle_;
    GraphPinVisibility pinVisibility_ = GraphPinVisibility::All;
    HashMap<Guid, DiagnosticMark> diagnostics_;
    HashMap<Guid, NodeEntry> nodes_;
    // 다음 배치에서 볼 노드와 dirty 표지다.
    HashMap<Guid, uint8> dirtyNodes_;
    Array<PendingEdge> edgeOps_;
    // 핀 목록 실패 Error 로그를 이미 남긴 노드다(노드마다 한 번).
    HashMap<Guid, bool> loggedPinFailures_;
    bool nodeRebuildPending_ = false;
    // 노드 Element를 만든 그래프다(graph_와 다르면 다음 배치에서 다시 만든다).
    Guid nodesGraph_;
    uint64 nodeRebuildCount_ = 0;
    Optional<GraphPinRef> hoveredPin_;
    Optional<nodegraph::GraphEdge> hoveredWire_;
    // 노드를 채운 문서의 도메인이다(연결선 색·약화 비율 조회).
    Name nodesDomain_;
    SharedPtr<GraphViewModel> model_;
    Guid graph_;
    GraphViewTransform view_;
    GraphViewStates states_;
    GraphCanvasStyle style_;
    Array<GraphGridLine> gridLines_;
    ViewChangedHandler onViewChanged_;
    ContextMenuHandler onContextMenu_;
    // 크기가 정해지면 전체 보기를 한다(처음 보는 그래프).
    bool fitPending_ = false;
    // 다음 배치에서 지금 그래프가 아직 있는지 본다(GraphRemoved·Reload).
    bool graphCheckPending_ = false;
    // 오른쪽 버튼 pan 상태다: 누른 그래프 점, 움직인 창 거리 합, 직전 창 위치.
    bool panning_ = false;
    Vec2 panGraphPoint_{};
    float panTravel_ = 0;
    Vec2 panLastWindow_{};
};

} // namespace rocks::editor
