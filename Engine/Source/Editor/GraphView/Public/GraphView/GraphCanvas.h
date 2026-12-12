#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <GraphView/GraphCanvasStyle.h>
#include <GraphView/GraphGrid.h>
#include <GraphView/GraphViewModel.h>
#include <GraphView/GraphViewStates.h>
#include <GraphView/GraphViewTransform.h>
#include <UiCore/Element.h>

namespace rocks::editor {

// 그래프 캔버스다(Docs/Design/NodeGraph 11.4절 NG5a — UE SNodePanel·SGraphPanel의 배경·이동·확대).
// 모델(GraphViewModel)의 그래프 하나를 보인다: 배경 채움과 격자(패널 좌표 — GD-V5·GD-V6), 오른쪽
// 버튼 끌기 pan(capture·커서 잠금 — GD-V4), 휠 확대(커서 점 고정, Ctrl로 1:1 위 — GD-V3), 전체
// 보기. 그래프를 바꾸면 그래프별 보기 상태(GraphViewStates)를 저장하고 꺼낸다(처음이면 크기가
// 정해진 뒤 전체 보기). 지금 그래프가 문서에서 사라지면 부모 또는 주 그래프로 돌아간다.
//
// 오른쪽 버튼을 움직임 문턱(PointerDragThreshold, 창 px) 안에서 떼면 문맥 메뉴 요청
// (SetOnContextMenu — NG5e 노드 메뉴)이다. 끈 뒤 떼면 커서를 누른 그래프 점의 지금 자리(패널 안으로
// 자름)에 둔다(UE SoftwareCursorPosition). 노드·연결선은 NG5b부터 이 위에 그린다.
//
// 수명: 모델 구독을 쥐고, 소멸·SetModel에서 뗀다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto canvas = SharedPtr<GraphCanvas>::TryMake(allocator, allocator);
//   (void)canvas.Value()->SetModel(model);
//   canvas.Value()->SetOnViewChanged(GraphCanvas::ViewChangedHandler::CreateLambda(
//       [](const GraphViewTransform& view) noexcept { UpdateZoomLabel(view); }));
class ROCKS_GRAPHVIEW_API GraphCanvas final : public ui::Element, private GraphViewModelListener {
    ROCKS_UI_ELEMENT(GraphCanvas, Element)

public:
    using ViewChangedHandler = Delegate<void(const GraphViewTransform&)>;
    // 문맥 메뉴 요청이다(인자는 누른 자리의 그래프 좌표).
    using ContextMenuHandler = Delegate<void(Vec2)>;

    explicit GraphCanvas(Allocator& allocator) noexcept;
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

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(ui::PointerSource source, uint32 user,
                              uint32 pointer) noexcept override;

private:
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

    Allocator& allocator_;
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
