#include "GraphArrowLayer.h"
#include "GraphCaptionLayer.h"
#include "GraphCommentLayer.h"
#include "GraphLayoutLookup.h"
#include "GraphNodeDirty.h"
#include "GraphNodeLayer.h"
#include "GraphNodeMarkLayer.h"
#include "GraphOverlayLayer.h"
#include "GraphTipBox.h"
#include "GraphViewClipboard.h"
#include "GraphViewLog.h"
#include "GraphWireLayer.h"

#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphDisplayName.h>
#include <GraphView/GraphFit.h>
#include <GraphView/GraphNodeContentBuilder.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphWireCurve.h>
#include <NodeGraph/GraphNameOrder.h>
#include <UiCore/InputMetrics.h>
#include <UiCore/LineStyle.h>
#include <UiCore/PaintList.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>

namespace rocks::editor {

namespace {

// 캔버스의 기본 크기다(부모가 크기를 주지 않을 때 — 그래프 화면은 보통 채움 자리에 놓인다).
constexpr Vec2 GraphCanvasDefaultSize{640.0f, 480.0f};

// 한 배치에 모을 dirty 노드 상한이다(넘으면 전부 다시 만든다 — 큰 붙여넣기·undo).
constexpr usize GraphCanvasMaxDirtyNodes = 256;
// 한 배치에 모을 간선 더하기·빼기 상한이다(넘으면 전부 다시 만든다).
constexpr usize GraphCanvasMaxPendingEdges = 1024;

// 정규 순서(id 순 — GI 불변식)인 노드 목록에서 id를 찾는다(없으면 null).
const nodegraph::GraphNode* FindGraphNode(const nodegraph::Graph& graph, Guid id) noexcept {
    const usize at = algo::LowerBound(
        graph.nodes.View(), id, [](const nodegraph::GraphNode& node, const Guid& key) noexcept {
            return nodegraph::CompareGuid(node.id, key) < 0;
        });
    return at < graph.nodes.Size() && graph.nodes[at].id == id ? &graph.nodes[at] : nullptr;
}

// 정규 순서인 노드 배치 목록에서 id를 찾는다(배치가 없으면 null).
const nodegraph::NodeLayout* FindNodeLayout(const nodegraph::GraphLayout* layout,
                                            Guid id) noexcept {
    if (layout == nullptr) {
        return nullptr;
    }

    const usize at = algo::LowerBound(
        layout->nodes.View(), id, [](const nodegraph::NodeLayout& node, const Guid& key) noexcept {
            return nodegraph::CompareGuid(node.node, key) < 0;
        });
    return at < layout->nodes.Size() && layout->nodes[at].node == id ? &layout->nodes[at] : nullptr;
}

// 노드 배치에서 다시 채울 값(고급 펼침·본문 접힘·말풍선)이 바뀌었는지다.
bool LayoutContentChanged(const nodegraph::NodeLayout* layout, bool showAdvanced, bool collapsed,
                          bool bubbleVisible, StringView bubble) noexcept {
    if (layout == nullptr) {
        return showAdvanced || !collapsed || bubbleVisible || !bubble.IsEmpty();
    }

    return layout->showAdvanced != showAdvanced || layout->collapsed != collapsed ||
           layout->bubbleVisible != bubbleVisible || !(layout->bubble.View() == bubble);
}

bool BoxContains(const Box2<float>& box, Vec2 point) noexcept {
    return point.x >= box.min.x && point.x < box.max.x && point.y >= box.min.y &&
           point.y < box.max.y;
}

ui::Brush SolidBrush() noexcept {
    ui::Brush brush;
    brush.mode = ui::BrushMode::Image;
    return brush;
}

const nodegraph::Graph* FindGraph(const nodegraph::GraphDocument& document, Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        if (graph.id == id) {
            return &graph;
        }
    }

    return nullptr;
}

// node를 가진 그래프다(하위 그래프 owner 노드의 그래프 — 부모).
Guid GraphOwningNode(const nodegraph::GraphDocument& document, Guid node) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& candidate : graph.nodes) {
            if (candidate.id == node) {
                return graph.id;
            }
        }
    }

    return Guid{};
}

} // namespace

GraphCanvas::GraphCanvas(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), defaultVisuals_(allocator),
      diagnostics_(allocator), nestedIssues_(allocator), nodes_(allocator), dirtyNodes_(allocator),
      edgeOps_(allocator), loggedPinFailures_(allocator), loggedFormMismatches_(allocator),
      staleWireNodes_(allocator), staleLookNodes_(allocator), relatedNodes_(allocator),
      captionNodes_(allocator), nodeMarkNodes_(allocator), fadedItems_(allocator),
      unusedNodes_(allocator), states_(allocator), gridLines_(allocator), selection_(allocator),
      preview_(allocator), commentSelection_(allocator), commentPreview_(allocator),
      shownSelection_(allocator), dragNodes_(allocator), dragComments_(allocator),
      renameText_(allocator), connectPins_(allocator), connectChecks_(allocator),
      connectMessages_(allocator), connectTexts_(allocator), connectDimmed_(allocator),
      connectMoveNodes_(allocator), menuPins_(allocator), menuEntries_(allocator),
      contextLinks_(allocator), contextLinkNodes_(allocator), contextBreakLabels_(allocator),
      contextJumpLabels_(allocator), contextStraightenLabels_(allocator),
      selectionScratch_(allocator), platform_(GraphViewClipboard()), loggedPinValues_(allocator),
      pinValues_(allocator, this) {
    SetClipToBounds(true);
    // 주석 층이 맨 아래다(GD-V90 — 격자 위, 연결선 아래).
    auto comments = SharedPtr<GraphCommentLayer>::TryMake(allocator, allocator, shaper_);
    if (!comments) {
        Log::Error(LogGraphView, "A graph canvas could not create its comment layer ({Error})",
                   ErrorCodeName(comments.Error()));
        return;
    }

    if (auto added = TryAddChild(comments.Value()); !added) {
        Log::Error(LogGraphView, "A graph canvas could not attach its comment layer ({Error})",
                   ErrorCodeName(added.Error()));
        return;
    }

    commentLayer_ = comments.Value();
    // 연결선 층이 노드 층보다 먼저(아래)다(GD-V17).
    auto wires = SharedPtr<GraphWireLayer>::TryMake(allocator, allocator);
    if (!wires) {
        Log::Error(LogGraphView, "A graph canvas could not create its wire layer ({Error})",
                   ErrorCodeName(wires.Error()));
        return;
    }

    if (auto added = TryAddChild(wires.Value()); !added) {
        Log::Error(LogGraphView, "A graph canvas could not attach its wire layer ({Error})",
                   ErrorCodeName(added.Error()));
        return;
    }

    wireLayer_ = wires.Value();
    // 화살표는 연결선 위, 노드 아래다(11.4.23절 GD-V170).
    auto arrows = SharedPtr<GraphArrowLayer>::TryMake(allocator, allocator);
    if (!arrows) {
        Log::Error(LogGraphView, "A graph canvas could not create its arrow layer ({Error})",
                   ErrorCodeName(arrows.Error()));
        return;
    }

    if (auto added = TryAddChild(arrows.Value()); !added) {
        Log::Error(LogGraphView, "A graph canvas could not attach its arrow layer ({Error})",
                   ErrorCodeName(added.Error()));
        return;
    }

    arrowLayer_ = arrows.Value();
    arrowLayer_->SetNodeStyle(nodeStyle_);
    auto layer = SharedPtr<GraphNodeLayer>::TryMake(allocator, allocator);
    if (!layer) {
        Log::Error(LogGraphView, "A graph canvas could not create its node layer ({Error})",
                   ErrorCodeName(layer.Error()));
        return;
    }

    if (auto added = TryAddChild(layer.Value()); !added) {
        Log::Error(LogGraphView, "A graph canvas could not attach its node layer ({Error})",
                   ErrorCodeName(added.Error()));
        return;
    }

    nodeLayer_ = layer.Value();
    nodeLayer_->SetNodeStyle(nodeStyle_);
    // 활동의 글은 노드들의 위, 덧층의 아래다(11.4.24절 GD-V179).
    auto captions = SharedPtr<GraphCaptionLayer>::TryMake(allocator, allocator, shaper_);
    if (!captions) {
        Log::Error(LogGraphView, "A graph canvas could not create its caption layer ({Error})",
                   ErrorCodeName(captions.Error()));
        return;
    }

    if (auto added = TryAddChild(captions.Value()); !added) {
        Log::Error(LogGraphView, "A graph canvas could not attach its caption layer ({Error})",
                   ErrorCodeName(added.Error()));
        return;
    }

    captionLayer_ = captions.Value();
    captionLayer_->SetNodeStyle(nodeStyle_);
    // 노드의 표시는 글 위, 덧층 아래다(11.4.25절 GD-V184).
    auto marks = SharedPtr<GraphNodeMarkLayer>::TryMake(allocator, allocator);
    if (!marks) {
        Log::Error(LogGraphView, "A graph canvas could not create its node mark layer ({Error})",
                   ErrorCodeName(marks.Error()));
        return;
    }

    if (auto added = TryAddChild(marks.Value()); !added) {
        Log::Error(LogGraphView, "A graph canvas could not attach its node mark layer ({Error})",
                   ErrorCodeName(added.Error()));
        return;
    }

    nodeMarkLayer_ = marks.Value();
    // 덧층이 맨 위다(marquee — GD-V23).
    auto overlay = SharedPtr<GraphOverlayLayer>::TryMake(allocator, allocator);
    if (!overlay) {
        Log::Error(LogGraphView, "A graph canvas could not create its overlay layer ({Error})",
                   ErrorCodeName(overlay.Error()));
        return;
    }

    if (auto added = TryAddChild(overlay.Value()); !added) {
        Log::Error(LogGraphView, "A graph canvas could not attach its overlay layer ({Error})",
                   ErrorCodeName(added.Error()));
        return;
    }

    overlayLayer_ = overlay.Value();
    // 노드 생성 메뉴 자리 anchor다(맨 뒤 자식 — 보이지 않고 누름을 받지 않는다, 11.4.7절 GD-V49).
    actionAnchor_ = AddMenuAnchor(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &GraphCanvas::MakeActionMenu), "node menu");
    // 노드·핀 문맥 메뉴 자리 anchor다(노드 생성 메뉴와 따로 — 11.4.7절 NG5e2b).
    contextAnchor_ =
        AddMenuAnchor(ui::MenuAnchor::MenuFactory::CreateRaw(this, &GraphCanvas::MakeContextMenu),
                      "context menu");
    // 호스트 팝업 자리 anchor다(OpenPopup — 11.4.7절 GD-V145).
    popupAnchor_ = AddMenuAnchor(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &GraphCanvas::TakePopup), "popup");
    if (popupAnchor_.Get() != nullptr) {
        popupAnchor_->SetOnOpenChanged(
            Delegate<void(bool)>::CreateRaw(this, &GraphCanvas::OnPopupOpenChanged));
    }
}

SharedPtr<ui::MenuAnchor> GraphCanvas::AddMenuAnchor(ui::MenuAnchor::MenuFactory&& factory,
                                                     StringView what) noexcept {
    auto anchor = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!anchor) {
        Log::Error(LogGraphView, "A graph canvas could not create its {Menu} anchor ({Error})",
                   what, ErrorCodeName(anchor.Error()));
        return {};
    }

    anchor.Value()->SetMenuFactory(Move(factory));
    if (auto added = TryAddChild(anchor.Value()); !added) {
        Log::Error(LogGraphView, "A graph canvas could not attach its {Menu} anchor ({Error})",
                   what, ErrorCodeName(added.Error()));
        return {};
    }

    return Move(anchor.Value());
}

GraphCanvas::~GraphCanvas() noexcept {
    // drag 중에 부서지면 bracket을 되돌린다(모델은 캔버스보다 오래 산다 — 열린 채 두면 Busy).
    if (DragBracketOpen()) {
        FinishNodeDrag(false);
    }

    ClearNodeThumbnail();
    // 이름 칸도 캔버스보다 오래 살 수 있다. 고치던 글은 버린다.
    DetachRename();

    if (connectMove_) {
        connectMove_ = false;
        (void)CloseConnectMove(model_, false);
    }

    // 노드 Element가 캔버스보다 오래 살 수 있어 값 편집기를 먼저 끊는다(열린 색 bracket은 되돌림).
    nodes_.ForEach([](const Guid&, NodeEntry& entry) noexcept {
        if (entry.element.Get() != nullptr) {
            entry.element->DetachPinValueEditors();
        }
    });

    if (model_.Get() != nullptr) {
        model_->RemoveListener(*this);
    }

    for (const SharedPtr<ui::MenuAnchor>* anchor :
         {&actionAnchor_, &contextAnchor_, &popupAnchor_}) {
        if (anchor->Get() != nullptr) {
            (*anchor)->DisconnectMenu();
        }
    }
}

Result<void> GraphCanvas::SetModel(const SharedPtr<GraphViewModel>& model) noexcept {
    // 옛 모델의 노드 drag는 취소한다(선택은 새 모델에서 뜻이 없다). 고치던 이름은 옛 모델에
    // 넣는다(초점을 잃을 때와 같다).
    (void)CancelInteraction();
    CloseRename(true, RenameFocused());
    ClearSelection();
    SetMarkedPin({});
    // 메뉴 항목은 옛 문서·등록표를 빌린다. 팝업은 옛 그래프의 것이다.
    CloseActionMenu();
    CloseContextMenu();
    ClosePopup();
    ClearNodeThumbnail();
    if (model_.Get() != nullptr) {
        model_->RemoveListener(*this);
    }

    model_ = SharedPtr<GraphViewModel>();
    states_.Clear();
    fadedItems_.Clear();
    unusedNodes_.Clear();
    graph_ = Guid{};
    view_ = GraphViewTransform{};
    viewGraph_ = Guid{};
    fitPending_ = false;
    jumpPending_.Reset();
    fitSelectionPending_ = false;
    pastePoint_.Reset();
    heldChord_.Reset();
    graphCheckPending_ = false;
    panning_ = false;
    loggedPinFailures_.Clear();
    loggedFormMismatches_.Clear();
    loggedPinValues_.Clear();
    diagnostics_.Clear();
    nestedIssues_.Clear();
    nestedIssuesPending_ = false;
    RequestNodeRebuild();
    if (model.Get() == nullptr) {
        onGraphSwitched_.ExecuteIfBound(GraphSwitch{.cause = GraphSwitchCause::ModelChanged});
        return Result<void>::Success();
    }

    if (auto added = model->AddListener(*this); !added) {
        onGraphSwitched_.ExecuteIfBound(GraphSwitch{.cause = GraphSwitchCause::ModelChanged});
        return added;
    }

    model_ = model;
    // 알림을 받는 쪽이 문서를 볼 수 있게 읽기를 먼저 끝낸다.
    Guid main;
    Result<void> known = Result<void>::Success();
    if (auto read = model_->Read(); read) {
        main = read.Value().Document().mainGraph;
    } else {
        known = Result<void>::Failure(read.Error());
    }

    if (!known) {
        // 닫힌 모델·읽지 못하는 세션이다 — 빈 캔버스로 둔다(다시 읽을 수 있으면 배치가 맞춘다).
        Log::Warning(LogGraphView, "A graph canvas could not read its model ({Error})",
                     ErrorCodeName(known.Error()));
        graphCheckPending_ = true;
        onGraphSwitched_.ExecuteIfBound(GraphSwitch{.cause = GraphSwitchCause::ModelChanged});
        return Result<void>::Success();
    }

    graph_ = main;
    fitPending_ = true;
    jumpPending_.Reset();
    fitSelectionPending_ = false;
    onGraphSwitched_.ExecuteIfBound(
        GraphSwitch{.to = graph_, .cause = GraphSwitchCause::ModelChanged});
    return Result<void>::Success();
}

Result<void> GraphCanvas::SetGraph(Guid graph) noexcept {
    return SwitchGraph(graph, GraphSwitchCause::Opened);
}

Result<void> GraphCanvas::SwitchGraph(Guid graph, GraphSwitchCause cause) noexcept {
    if (model_.Get() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Guid parent;
    {
        auto read = model_->Read();
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        const nodegraph::GraphDocument& document = read.Value().Document();
        const nodegraph::Graph* found = FindGraph(document, graph);
        if (found == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (!(found->ownerNode == Guid{})) {
            parent = GraphOwningNode(document, found->ownerNode);
        }
    }

    if (graph == graph_) {
        return Result<void>::Success();
    }

    // 선택은 그래프마다다(UE 패널 하나에 선택 하나 — 그래프를 바꾸면 비운다). 열린 노드 메뉴의
    // 자리·끈 핀은 예전 그래프 것이라 닫는다. 고치던 이름은 예전 그래프에 넣는다.
    (void)CancelInteraction();
    CloseRename(true, RenameFocused());
    ClearSelection();
    SetMarkedPin({});
    CloseActionMenu();
    CloseContextMenu();
    ClosePopup();
    jumpPending_.Reset();
    fitSelectionPending_ = false;
    pastePoint_.Reset();
    heldChord_.Reset();
    GraphSwitch change{.from = graph_, .fromView = {}, .to = graph, .cause = cause};
    if (cause == GraphSwitchCause::Removed) {
        // 사라진 그래프의 보기는 버린다(같은 id가 다시 생기면 처음처럼 전체 보기).
        states_.Remove(graph_);
    } else if (!(graph_ == Guid{}) && IsViewSettled()) {
        // 아직 맞추지 않은 보기는 저장하지 않는다(다시 오면 처음처럼 전체 보기).
        if (auto stored = states_.Store(graph_, view_); !stored) {
            return stored;
        }

        change.fromView = view_;
    }

    if (!(parent == Guid{})) {
        if (auto parented = states_.SetParent(graph, parent); !parented) {
            return parented;
        }
    }

    graph_ = graph;
    viewGraph_ = Guid{};
    if (Optional<GraphViewTransform> saved = states_.Find(graph)) {
        fitPending_ = false;
        SetView(*saved);
    } else {
        fitPending_ = true;
        InvalidateArrangement();
        InvalidatePaint();
    }

    onGraphSwitched_.ExecuteIfBound(change);
    return Result<void>::Success();
}

void GraphCanvas::SetView(const GraphViewTransform& view) noexcept {
    // 사용자가 정한 보기가 대기 중인 첫 전체 보기·점프보다 앞선다.
    fitPending_ = false;
    jumpPending_.Reset();
    fitSelectionPending_ = false;
    view_ = view;
    ViewChanged();
}

bool GraphCanvas::FitAll() noexcept {
    Optional<GraphViewTransform> fitted = ComputeFit(GetGeometry().size);
    if (!fitted) {
        return false;
    }

    SetView(*fitted);
    return true;
}

Optional<GraphViewTransform> GraphCanvas::ComputeFit(Vec2 size) noexcept {
    Array<Box2<float>> boxes(allocator_);
    if (auto collected = CollectBoxes(boxes); !collected) {
        Log::Warning(LogGraphView, "A graph canvas could not collect its node boxes ({Error})",
                     ErrorCodeName(collected.Error()));
        return {};
    }

    return FitGraphBox(boxes.View(), size);
}

void GraphCanvas::SetStyle(const GraphCanvasStyle& style) noexcept {
    style_ = style;
    InvalidatePaint();
}

void GraphCanvas::SetOnViewChanged(ViewChangedHandler&& handler) noexcept {
    onViewChanged_ = Move(handler);
}

void GraphCanvas::SetOnContextMenu(ContextMenuHandler&& handler) noexcept {
    onContextMenu_ = Move(handler);
}

void GraphCanvas::SetOnExtendContextMenu(ExtendContextMenuHandler&& handler) noexcept {
    onExtendContextMenu_ = Move(handler);
}

Vec2 GraphCanvas::ComputeDesiredSize(float) const noexcept {
    return GraphCanvasDefaultSize;
}

Result<void> GraphCanvas::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    // 메뉴 자리 anchor는 원점에 크기 0이다(지점은 OpenAt이 준다 — UiToolkit 26.9절).
    for (const SharedPtr<ui::MenuAnchor>* anchor :
         {&actionAnchor_, &contextAnchor_, &popupAnchor_}) {
        if (anchor->Get() == nullptr) {
            continue;
        }

        if (auto placed =
                (*anchor)->ArrangeIfNeeded(geometry.MakeChild({}, {1, 0, 0, 1, 0, 0}, {}, {}));
            !placed) {
            return placed;
        }
    }

    SyncGraph();

    // 모은 노드 변경을 반영하고 새·다시 채운 노드를 이 배치 안에서 잰다(측정은 이번 프레임
    // Prepass 뒤라 직접 부른다 — 끝점·상자·전체 보기가 측정 상자를 쓴다).
    SyncNodes();
    SyncComments();
    // 사라진 노드와 주석을 선택에서 뺀다(GD-V20).
    PruneSelection();
    // 연결 drag 중 바깥 변경이 있었으면 시작 핀·대상·흐림을 다시 본다(NG5d1).
    if (leftGesture_ == LeftGesture::Connect && connectStale_) {
        const bool moving = connectMove_;
        RevalidateConnect();
        // 시작 핀을 모두 잃어 옮기기 bracket을 되돌렸으면(NG5d2 GD-V42) 되돌림 통지가 모은 변경을
        // 이 배치에서 반영한다(배치가 끝나면 무효화 표지가 지워진다).
        if (moving && leftGesture_ != LeftGesture::Connect) {
            SyncNodes();
            SyncComments();
            PruneSelection();
        }
    }

    // 표시한 핀과의 판정은 바깥 변경으로 바뀔 수 있다.
    if (markStale_) {
        markStale_ = false;
        ShowMarkFeedback(hoveredPin_, true);
    }

    if (commentLayer_.Get() != nullptr) {
        const float scale = MeasuredLayoutScale();
        if (auto measured = commentLayer_->Prepass(scale > 0.0f ? scale : 1.0f); !measured) {
            Log::Warning(LogGraphView, "A graph canvas could not measure its comments ({Error})",
                         ErrorCodeName(measured.Error()));
        }
    }

    if (nodeLayer_.Get() != nullptr) {
        const float scale = MeasuredLayoutScale();
        if (auto measured = nodeLayer_->Prepass(scale > 0.0f ? scale : 1.0f); !measured) {
            Log::Warning(LogGraphView, "A graph canvas could not measure its nodes ({Error})",
                         ErrorCodeName(measured.Error()));
        }
    }

    // 연결 노드의 자리는 보기를 정하기 전에 있어야 한다. 전체 맞추기와 찾아가기가 그 상자를 쓴다.
    PlaceLinks();

    // 처음 보는 그래프는 크기가 정해진 뒤 전체 보기다(노드가 없으면 기본 보기 그대로). 배치 중이라
    // 다시 배치를 요청하지 않고 보기만 바꾼 뒤 알린다.
    if (fitPending_ && geometry.size.x > 0.0f && geometry.size.y > 0.0f) {
        fitPending_ = false;
        viewGraph_ = graph_;
        if (Optional<GraphViewTransform> fitted = ComputeFit(geometry.size)) {
            view_ = *fitted;
            InvalidatePaint();
            onViewChanged_.ExecuteIfBound(view_);
        }
    }

    if (jumpPending_ && geometry.size.x > 0.0f && geometry.size.y > 0.0f) {
        ApplyPendingJump(geometry.size);
    }

    if (fitSelectionPending_ && geometry.size.x > 0.0f && geometry.size.y > 0.0f) {
        fitSelectionPending_ = false;
        viewGraph_ = graph_;
        if (Optional<GraphViewTransform> fitted = ComputeSelectionFit(geometry.size)) {
            view_ = *fitted;
            InvalidatePaint();
            onViewChanged_.ExecuteIfBound(view_);
        }
    }

    if (auto grid = ComputeGraphGridLines(view_, geometry.size, gridLines_); !grid) {
        Log::Warning(LogGraphView, "A graph canvas could not lay out its grid ({Error})",
                     ErrorCodeName(grid.Error()));
        gridLines_.Clear();
    }

    if (commentLayer_.Get() != nullptr) {
        commentLayer_->SetView(view_);
        if (auto arranged = commentLayer_->Arrange(geometry.MakeChild(geometry.size, {}, {}, {}));
            !arranged) {
            return arranged;
        }
    }

    if (auto placed = PlaceCommentRename(geometry); !placed) {
        return placed;
    }

    if (auto placed = PlaceNodeRename(geometry); !placed) {
        return placed;
    }

    if (nodeLayer_.Get() == nullptr) {
        return Result<void>::Success();
    }

    // 보기와 노드가 그대로면 건너뛴다. 활동의 글이 바뀌는 것만으로 노드를 다시 놓지 않는다.
    nodeLayer_->SetView(view_);
    if (auto arranged = nodeLayer_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {}, {}, {}));
        !arranged) {
        return arranged;
    }

    // 배치 안에서 정한 보기(전체 보기 등)도 값 편집기를 보일 수 있다.
    pinEditorsShown_ = pinEditorsShown_ || view_.Detail() >= GraphDetail::Medium;
    ApplyVisibleConnectDims();

    // 연결선은 노드를 놓은 뒤의 핀 자리로 잇는다(GD-V10).
    if (wireLayer_.Get() == nullptr) {
        return Result<void>::Success();
    }

    if (auto placed = PlaceWires(geometry.size); !placed) {
        return placed;
    }

    PlaceConnectPreview();
    PlaceRelinkPreview();
    PlaceSlice();
    if (auto wired = wireLayer_->Arrange(geometry.MakeChild(geometry.size, {}, {}, {})); !wired) {
        return wired;
    }

    if (arrowLayer_.Get() != nullptr) {
        arrowLayer_->SetView(view_);
        if (auto arranged = arrowLayer_->Arrange(geometry.MakeChild(geometry.size, {}, {}, {}));
            !arranged) {
            return arranged;
        }
    }

    if (auto placed = PlaceCaptions(geometry); !placed) {
        return placed;
    }

    if (auto placed = PlaceNodeMarks(geometry); !placed) {
        return placed;
    }

    if (overlayLayer_.Get() == nullptr) {
        return Result<void>::Success();
    }

    SyncStateTexts();
    // marquee는 그래프 좌표로 쥐고 보기가 바뀔 때마다 패널 좌표로 다시 놓는다(자동 pan).
    Optional<Box2<float>> marquee;
    if (const Optional<Box2<float>> box = MarqueeBox()) {
        marquee = Box2<float>(view_.GraphToPanel(box->min), view_.GraphToPanel(box->max));
    }

    overlayLayer_->SetMarquee(marquee);
    return overlayLayer_->Arrange(geometry.MakeChild(geometry.size, {}, {}, {}));
}

void GraphCanvas::SetCornerText(const Text& text) noexcept {
    if (overlayLayer_.Get() == nullptr) {
        return;
    }

    SharedPtr<ui::TextLabel> label;
    if (!text.IsEmpty()) {
        auto made = ui::MakeStyledLabel(allocator_, shaper_, text, GraphCornerTextFont);
        if (!made) {
            Log::Warning(LogGraphView, "A graph canvas could not create its corner text ({Error})",
                         ErrorCodeName(made.Error()));
        } else {
            label = Move(made.Value());
            label->SetColor(GraphCornerTextColor);
        }
    }

    if (auto placed = overlayLayer_->SetCorner(label); !placed) {
        Log::Warning(LogGraphView, "A graph canvas could not attach its corner text ({Error})",
                     ErrorCodeName(placed.Error()));
    }
}

const ui::TextLabel* GraphCanvas::CornerLabel() const noexcept {
    return overlayLayer_.Get() != nullptr ? overlayLayer_->Corner().Get() : nullptr;
}

void GraphCanvas::SetNotice(const Text& text) noexcept {
    if (overlayLayer_.Get() == nullptr) {
        return;
    }

    SharedPtr<ui::Element> box;
    Result<void> made = Result<void>::Success();
    if (!text.IsEmpty()) {
        auto line = MakeGraphTipLine(
            allocator_, shaper_,
            ui::StyleBrush::Svg(ui::icons::Warning, ui::icons::Icon16, ui::ThemeSlot::AccentYellow),
            text, ui::ToolTipTextSize(*this));
        auto tip = line ? MakeGraphTipBox(allocator_, line.Value()) : Move(line);
        if (tip) {
            box = Move(tip.Value());
        } else {
            made = Result<void>::Failure(tip.Error());
        }
    }

    // 만들지 못했어도 앞의 알림은 지운다.
    const auto placed = overlayLayer_->SetNotice(box);
    made = made && !placed ? Result<void>::Failure(placed.Error()) : Move(made);
    if (!made) {
        Log::Warning(LogGraphView, "A graph canvas could not show its notice ({Error})",
                     ErrorCodeName(made.Error()));
    }
}

const ui::Element* GraphCanvas::NoticeBox() const noexcept {
    return overlayLayer_.Get() != nullptr ? overlayLayer_->Notice().Get() : nullptr;
}

Result<void> GraphCanvas::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::Geometry& geometry = GetGeometry();
    auto painted = list.TryAddBrush(geometry.MakeChild(geometry.size, {}, {}, {}), SolidBrush(),
                                    style_.background, layer);
    if (!painted || !style_.showGrid) {
        return painted;
    }

    // 일반선을 먼저, 규칙·원점선을 그 위에 그린다(UE: 규칙선은 한 층 위).
    for (int32 pass = 0; pass < 2 && painted; ++pass) {
        for (const GraphGridLine& line : gridLines_) {
            const bool regular = line.kind == GraphGridLineKind::Regular;
            if (regular != (pass == 0)) {
                continue;
            }

            ui::LineStyle style;
            style.color = line.kind == GraphGridLineKind::Regular ? style_.regularLine
                          : line.kind == GraphGridLineKind::Rule  ? style_.ruleLine
                                                                  : style_.originLine;
            style.thickness = style_.gridLineThickness;
            const Vec2 points[] = {line.vertical ? Vec2{line.position, 0.0f}
                                                 : Vec2{0.0f, line.position},
                                   line.vertical ? Vec2{line.position, geometry.size.y}
                                                 : Vec2{geometry.size.x, line.position}};
            painted = list.TryAddLines(geometry, points, style, layer);
            if (!painted) {
                break;
            }
        }
    }

    return painted;
}

ui::PointerReply GraphCanvas::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    const Optional<Vec2> local = Local(event.position);
    if (!local) {
        return Element::OnPointerEvent(event);
    }

    // 붙이는 자리는 마지막 포인터 이동의 그래프 점이다(UE SNodePanel::OnMouseMove PastePosition —
    // 11.4.8절 GD-V64, pan 중이면 아래에서 패널 가운데로 바꾼다).
    if (event.type == ui::PointerEventType::Move) {
        pastePoint_ = view_.PanelToGraph(*local);
    }

    // 새 누름은 이름 고치기 예약을 거둔다(11.4.21절 GD-V162).
    if (event.type == ui::PointerEventType::Down) {
        CancelNodeRenameTimer();
    }

    // 왼쪽 버튼 몸짓(선택·노드 drag·marquee — NG5c)이다.
    if (Optional<ui::PointerReply> left = HandleLeftPointer(event, *local)) {
        return *left;
    }

    switch (event.type) {
    case ui::PointerEventType::Wheel: {
        const int32 steps = GraphWheelSteps(event.wheel);
        if (steps == 0) {
            return {.handled = true};
        }

        fitPending_ = false;
        jumpPending_.Reset();
        fitSelectionPending_ = false;
        (void)view_.ZoomAbout(*local, steps, ControlDown(event.userId));
        ViewChanged();
        return {.handled = true};
    }
    case ui::PointerEventType::Down:
        if (event.button != input::MouseButton::Right || panning_) {
            break;
        }

        return BeginPan(event, *local);
    case ui::PointerEventType::Move: {
        if (!panning_) {
            // capture 없는 이동은 hover 핀·연결선을 기억한다(강조 — NG5b2).
            GraphHit hit = HitTestGraph(*local);
            // 표시 위는 그 노드의 몸통이다(11.4.25절 GD-V184).
            const Optional<Guid> mark = NodeMarkAt(*local);
            if (mark) {
                hit = GraphHit{};
                hit.kind = GraphHitKind::Node;
                hit.node = *mark;
            }

            SetHoverNodeMark(mark);
            if (!WiresEditable()) {
                // 이을 수 없으면 테두리를 밝히지 않는다.
                hit = BorderAsNode(hit);
            }

            Optional<GraphPinRef> pin;
            Optional<nodegraph::GraphEdge> wire;
            Optional<Guid> node;
            if (hit.kind == GraphHitKind::Pin) {
                pin = GraphPinRef{hit.node, hit.pin, hit.direction};
                node = hit.node;
            } else if (hit.kind == GraphHitKind::Node || ButtonOfHit(hit.kind)) {
                node = hit.node;
            } else if (hit.kind == GraphHitKind::Wire) {
                wire = hit.edge;
            }

            SetHover(pin, wire);
            SetHoverNode(node);
            SetHoverArrowEnd(hit.kind == GraphHitKind::ArrowEnd ? Optional<GraphArrowEnd>(hit.arrow)
                                                                : Optional<GraphArrowEnd>());
            // 표시한 핀이 있으면 그 핀과 이을 수 있는지 보인다(11.4.15절 GD-V129).
            // 테두리에는 핀 표시가 없다.
            ShowMarkFeedback(
                BorderAsNode(hit).kind == GraphHitKind::Pin ? pin : Optional<GraphPinRef>(), false);
            AnchorMarkFeedback(*local);
            // 화살표 줄 단추 바탕이다(11.4.11절 ME0c — 바꿀 수 있을 때만). 누르는 중의 바탕은
            // 누른 포인터의 이동만 바꾼다(다른 포인터 hover가 지우지 않게).
            if (leftGesture_ != LeftGesture::ButtonPress) {
                if (const Optional<GraphNodeButton> button = ButtonOfHit(hit.kind)) {
                    SetButtonLook(hit.node, *button, GraphAdvancedArrowState::Hovered);
                } else {
                    ClearButtonLook();
                }
            }

            break;
        }

        return MovePan(event);
    }
    case ui::PointerEventType::Up:
        if (!panning_) {
            break;
        }

        if (event.button != input::MouseButton::Right) {
            // 확대에 쓴 버튼을 떼면 다시 보기 옮기기다. 왼쪽 몸짓에서 넘어왔으면 capture가 왼쪽
            // 버튼의 것이라, 다시 청하지 않으면 여기서 풀린다.
            return {.handled = true, .capture = true};
        }

        return EndPan(event);
    default:
        break;
    }

    return Element::OnPointerEvent(event);
}

void GraphCanvas::OnPointerCaptureLost(ui::PointerSource source, uint32 user,
                                       uint32 pointer) noexcept {
    panning_ = false;
    // 노드 drag는 commit하고 marquee는 버린다(UE OnMouseCaptureLost → FinalizeNodeMovements).
    if (DragBracketOpen()) {
        FinishNodeDrag(true);
    }

    if (leftGesture_ != LeftGesture::None) {
        ResetLeftGesture();
    }

    Element::OnPointerCaptureLost(source, user, pointer);
}

void GraphCanvas::OnMouseLeave(uint32 user) noexcept {
    SetHoverNodeMark({});
    SetHover({}, {});
    ShowMarkFeedback({}, false);
    SetHoverNode({});
    SetHoverArrowEnd({});
    // 누르는 중이 아니면 화살표 줄 바탕도 지운다(누르는 중은 capture가 사건을 받는다).
    if (leftGesture_ != LeftGesture::ButtonPress) {
        ClearButtonLook();
    }

    Element::OnMouseLeave(user);
}

void GraphCanvas::OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool) noexcept {
    // 메뉴가 열린 동안 모델이 바뀌면 닫는다 — 같은 모델을 거친 호스트 Undo 같은 자기 변경도 항목·끈
    // 핀을 낡게 한다(GD-V12, 11.4.7절 GD-V49). 메뉴 항목 실행은 Execute 전에 이미 닫았다.
    CloseActionMenu();
    CloseContextMenu();
    // 연결 drag 중이면 다음 배치에서 시작 핀·판정을 다시 본다(통지 안에서는 읽지 않는다).
    if (leftGesture_ == LeftGesture::Connect) {
        connectStale_ = true;
        InvalidateArrangement();
    }

    // 떠 있는 노드 툴팁의 글이 달라졌을 수 있다(GD-V174).
    RestartNodeToolTip();
    // 옮기던 화살표가 달라졌을 수 있다(GD-V173).
    if (leftGesture_ == LeftGesture::Relink) {
        Log::Info(LogGraphView,
                  "A graph canvas connection move ended because the graph changed; nothing is "
                  "moved");
        ResetLeftGesture();
        leftGesture_ = LeftGesture::Ended;
    }

    // 통지 콜백 안에서는 읽지 않고 바뀐 노드만 모은다(다음 배치에서 읽기 한 번 — GD15).
    using Kind = nodegraph::GraphChangeKind;
    for (const nodegraph::GraphChange& change : batch.changes) {
        // 다른 그래프의 노드도 그 주인 노드의 표시를 바꾼다.
        const bool structural =
            change.kind == Kind::GraphAdded || change.kind == Kind::GraphRemoved ||
            change.kind == Kind::NodeAdded || change.kind == Kind::NodeRemoved ||
            change.kind == Kind::DocumentReloaded;
        if (structural && !diagnostics_.IsEmpty()) {
            RequestNestedIssueSync();
        }

        DropLostNodeRename(change);
        // 누르고 있던 표시의 노드가 사라졌다.
        if (change.kind == Kind::GraphRemoved || change.kind == Kind::DocumentReloaded ||
            (change.kind == Kind::NodeRemoved && change.node == pressNode_)) {
            DropNodeMarkPress();
        }

        switch (change.kind) {
        case Kind::GraphRemoved:
            if (change.graph == graph_) {
                graphCheckPending_ = true;
                InvalidateArrangement();
            }

            break;
        case Kind::DocumentReloaded:
            graphCheckPending_ = true;
            RequestNodeRebuild();
            break;
        case Kind::NodeTypesChanged:
            RequestNodeRebuild();
            break;
        case Kind::NodeAdded:
        case Kind::NodeRemoved:
            if (change.graph == graph_) {
                MarkNodeDirty(change.node, GraphNodeDirtyFill | GraphNodeDirtyLayout);
            }

            break;
        case Kind::NodePropertiesChanged:
        case Kind::NodePinsChanged:
        case Kind::InputDefaultChanged:
        case Kind::RetainedPinChanged:
        case Kind::NodeEnableStateChanged:
            if (change.graph == graph_) {
                MarkNodeDirty(change.node, GraphNodeDirtyFill);
            }

            break;
        case Kind::EdgeAdded:
        case Kind::EdgeRemoved:
            if (change.graph == graph_) {
                RecordEdge(change, change.kind == Kind::EdgeAdded);
                MarkNodeDirty(change.node, GraphNodeDirtyFill);
                MarkNodeDirty(change.other, GraphNodeDirtyFill);
            }

            break;
        case Kind::CommentChanged:
            if (change.graph == graph_) {
                RequestCommentSync();
            }

            break;
        case Kind::GraphRenamed:
            // 어느 노드의 그래프인지는 통지 안에서 읽지 않는다. 그런 노드는 몇 개 되지 않는다.
            nodes_.ForEach([this](const Guid& id, const NodeEntry& entry) noexcept {
                if (entry.hasGraphTitle) {
                    MarkNodeDirty(id, GraphNodeDirtyFill);
                }
            });

            break;
        case Kind::NodeLayoutChanged:
            if (change.graph == graph_) {
                MarkNodeDirty(change.node, GraphNodeDirtyLayout);
            }

            break;
        default:
            // EdgeOrderChanged·책갈피·그래프 더하기는 노드 모양과 무관하다
            // (GraphBoundaryChanged는 함께 오는 NodePinsChanged로 처리한다).
            break;
        }
    }

    InvalidatePaint();
}

void GraphCanvas::OnModelClosed() noexcept {
    CloseActionMenu();
    CloseContextMenu();
    ClosePopup();
    RestartNodeToolTip();
    // 연결 drag는 끝낸다(이을 문서가 없다 — capture는 버튼을 뗄 때 놓는다).
    if (leftGesture_ == LeftGesture::Connect) {
        Log::Info(LogGraphView,
                  "A graph canvas pin connection ended because its model closed; nothing is "
                  "connected");
        ResetLeftGesture();
        leftGesture_ = LeftGesture::Ended;
    } else if (leftGesture_ == LeftGesture::Slice || leftGesture_ == LeftGesture::PinMark ||
               leftGesture_ == LeftGesture::Relink) {
        ResetLeftGesture();
        leftGesture_ = LeftGesture::Ended;
    }

    SetMarkedPin({});
    // 고치던 이름을 넣을 문서도 없다.
    CloseRename(false, false);
    // 닫힌 모델은 다시 읽을 수 없다 — 예전 노드를 남기지 않는다.
    ClearNodes();
    if (commentLayer_.Get() != nullptr) {
        commentLayer_->ClearComments();
    }

    dirtyNodes_.Clear();
    edgeOps_.Clear();
    nodeRebuildPending_ = false;
    commentsPending_ = false;
    nestedIssues_.Clear();
    nestedIssuesPending_ = false;
    InvalidateArrangement();
    InvalidatePaint();
}

Optional<Vec2> GraphCanvas::Local(Vec2 windowPoint) const noexcept {
    ui::AffineTransform2D inverse;
    if (!GetGeometry().render.TryInverse(inverse)) {
        return {};
    }

    return inverse.Apply(windowPoint);
}

bool GraphCanvas::ControlDown(uint32 user) const noexcept {
    const ui::Application* app = ui::Application::Find(*this);
    return app != nullptr && app->IsControlDown(user);
}

void GraphCanvas::ViewChanged() noexcept {
    viewGraph_ = graph_;
    // 값 편집기가 숨는 순간 초점 있는 칸을 지금(배치 전) 확정한다(GD-V52 — 배치 안에서 Execute·
    // 초점 이동을 하지 않는다. 반영 통지는 다음 배치의 SyncNodes가 받는다). 숨은 동안에는 초점을
    // 받을 칸이 없다.
    const bool editorsShown = view_.Detail() >= GraphDetail::Medium;
    const bool hidden = pinEditorsShown_ && !editorsShown;
    pinEditorsShown_ = editorsShown;
    if (hidden) {
        nodes_.ForEach([](const Guid&, NodeEntry& entry) noexcept {
            if (entry.element.Get() != nullptr) {
                entry.element->FlushPinValueEdits();
            }
        });
    }

    InvalidateArrangement();
    InvalidatePaint();
    onViewChanged_.ExecuteIfBound(view_);
}

void GraphCanvas::SyncGraph() noexcept {
    if (graphCheckPending_) {
        graphCheckPending_ = false;
        ResolveGraph();
    }
}

void GraphCanvas::ResolveGraph() noexcept {
    if (model_.Get() == nullptr) {
        return;
    }

    Guid next;
    {
        auto read = model_->Read();
        if (!read) {
            // 닫힌 모델이다 — 지금 그래프를 그대로 두고 다음 통지에서 다시 본다.
            Log::Warning(LogGraphView,
                         "A graph canvas could not read its model to check its graph ({Error})",
                         ErrorCodeName(read.Error()));
            return;
        }

        next = states_.Resolve(read.Value().Document(), graph_);
    }

    if (next == graph_) {
        return;
    }

    if (!(next == Guid{})) {
        const Result<void> moved = SwitchGraph(next, GraphSwitchCause::Removed);
        if (moved) {
            return;
        }

        Log::Warning(LogGraphView, "A graph canvas could not return to a remaining graph ({Error})",
                     ErrorCodeName(moved.Error()));
    }

    // 보일 그래프가 없다. 사라진 그래프에 연 메뉴를 닫고 비운다.
    CloseActionMenu();
    CloseContextMenu();
    ClosePopup();
    const Guid removed = graph_;
    states_.Remove(graph_);
    graph_ = Guid{};
    onGraphSwitched_.ExecuteIfBound(
        GraphSwitch{.from = removed, .cause = GraphSwitchCause::Removed});
}

Result<void> GraphCanvas::CollectBoxes(Array<Box2<float>>& out) noexcept {
    out.Clear();
    if (model_.Get() == nullptr || graph_ == Guid{}) {
        return Result<void>::Success();
    }

    auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    for (const nodegraph::GraphLayout& layout : read.Value().Layout().graphs) {
        if (!(layout.graph == graph_)) {
            continue;
        }

        // 노드는 측정 상자다(아직 재지 않은 노드는 위치 점 — NodeLayout::size는 기본 시각이 쓰지
        // 않는다, GD-V18).
        for (const nodegraph::NodeLayout& node : layout.nodes) {
            const Optional<Box2<float>> measured = NodeBounds(node.node);
            if (auto pushed = out.TryPushBack(measured ? *measured
                                                       : Box2<float>(node.position, node.position));
                !pushed) {
                return pushed;
            }
        }

        for (const nodegraph::CommentBox& comment : layout.comments) {
            const Vec2 size{math::Max(comment.size.x, 0.0f), math::Max(comment.size.y, 0.0f)};
            if (auto pushed = out.TryPushBack(Box2<float>(
                    comment.position, {comment.position.x + size.x, comment.position.y + size.y}));
                !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

void GraphCanvas::SetVisuals(const SharedPtr<const GraphVisualRegistry>& visuals) noexcept {
    visuals_ = visuals;
    RequestNodeRebuild();
}

void GraphCanvas::SetNodeStyle(const GraphNodeStyle& style) noexcept {
    nodeStyle_ = style;
    if (nodeLayer_.Get() != nullptr) {
        nodeLayer_->SetNodeStyle(style);
    }

    if (arrowLayer_.Get() != nullptr) {
        arrowLayer_->SetNodeStyle(style);
    }

    if (captionLayer_.Get() != nullptr) {
        captionLayer_->SetNodeStyle(style);
    }

    RequestNodeRebuild();
}

void GraphCanvas::SetPinVisibility(GraphPinVisibility visibility) noexcept {
    if (visibility == pinVisibility_) {
        return;
    }

    pinVisibility_ = visibility;
    RequestNodeRebuild();
}

void GraphCanvas::SetPinPresenter(const SharedPtr<GraphPinPresenter>& presenter) noexcept {
    // 떠 있는 작은 그림의 처리기도 놓는 재료를 쓸 수 있다.
    ClearNodeThumbnail();
    pinPresenter_ = presenter;
    RestartNodeToolTip();
    RequestNodeRebuild();
    onPresentationChanged_.ExecuteIfBound();
}

void GraphCanvas::SetNodeBodySource(const SharedPtr<GraphNodeBodySource>& source) noexcept {
    bodySource_ = source;
    RequestNodeRebuild();
}

void GraphCanvas::SetOnPreviewNode(PreviewNodeHandler&& handler) noexcept {
    const bool shows = handler.IsBound();
    const bool changed = shows != onPreviewNode_.IsBound();
    onPreviewNode_ = Move(handler);
    if (changed) {
        RequestNodeRebuild();
    }
}

void GraphCanvas::SetPreviewedNode(Guid node) noexcept {
    if (node == previewedNode_) {
        return;
    }

    const auto show = [this](bool previewed) noexcept {
        NodeEntry* entry = nodes_.Find(previewedNode_);
        if (entry != nullptr && entry->element.Get() != nullptr) {
            entry->element->SetPreviewed(previewed);
        }
    };
    show(false);
    previewedNode_ = node;
    show(true);
}

void GraphCanvas::RefreshPinPresentation() noexcept {
    if (!pinPresenter_) {
        return;
    }

    pinPresentationPending_ = true;
    InvalidateArrangement();
}

void GraphCanvas::MarkAllNodesDirty() noexcept {
    // 배치 안에서 불린다 — 다시 배치를 청하지 않는다.
    bool recorded = nodes_.Count() <= GraphCanvasMaxDirtyNodes;
    nodes_.ForEach([&](const Guid& id, NodeEntry&) noexcept {
        if (!recorded) {
            return;
        }

        auto added = dirtyNodes_.FindOrAdd(Guid(id), uint8(0));
        recorded = added.IsOk();
        if (recorded) {
            *added.Value().value |= GraphNodeDirtyFill;
        }
    });
    if (!recorded) {
        nodeRebuildPending_ = true;
    }
}

void GraphCanvas::SetWireShape(GraphWireShape shape) noexcept {
    if (shape == wireShape_) {
        return;
    }

    wireShape_ = shape;
    InvalidateArrangement();
    InvalidatePaint();
}

Result<void> GraphCanvas::SetUnusedNodes(Span<const Guid> nodes) noexcept {
    HashSet<Guid> next(allocator_);
    if (auto reserved = next.Reserve(nodes.Size()); !reserved) {
        return reserved;
    }

    for (const Guid& node : nodes) {
        if (auto added = next.Add(Guid(node)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    // 바뀐 노드만 다시 채운다. 다른 노드의 입력 중인 칸은 그대로다.
    for (const Guid& node : unusedNodes_) {
        if (!next.Contains(node)) {
            MarkNodeDirty(node, GraphNodeDirtyFill);
        }
    }

    for (const Guid& node : next) {
        if (!unusedNodes_.Contains(node)) {
            MarkNodeDirty(node, GraphNodeDirtyFill);
        }
    }

    unusedNodes_ = Move(next);
    return Result<void>::Success();
}

Result<void>
GraphCanvas::SetDiagnostics(Span<const nodegraph::GraphDiagnostic> diagnostics) noexcept {
    HashMap<Guid, DiagnosticMark> next(allocator_);
    for (const nodegraph::GraphDiagnostic& diagnostic : diagnostics) {
        if (diagnostic.node == Guid{} ||
            diagnostic.severity == nodegraph::GraphDiagnosticSeverity::Info) {
            continue;
        }

        // 띠는 가장 심한 것이고 툴팁은 받은 순서의 글 전부다.
        DiagnosticMark* mark = next.Find(diagnostic.node);
        if (mark == nullptr) {
            auto added = next.FindOrAdd(Guid(diagnostic.node), DiagnosticMark(allocator_));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            mark = added.Value().value;
        }

        ++mark->count;
        if (diagnostic.severity > mark->severity) {
            mark->severity = diagnostic.severity;
        }

        Result<void> joined =
            mark->message.IsEmpty() ? Result<void>::Success() : mark->message.TryAppend("\n");
        if (joined) {
            joined = mark->message.TryAppend(diagnostic.message.View());
        }

        if (!joined) {
            return joined;
        }
    }

    // 표지가 바뀐 노드만 다시 채운다. 다른 노드의 입력 중인 칸은 그대로다.
    diagnostics_.ForEach([&](const Guid& node, DiagnosticMark&) noexcept {
        if (next.Find(node) == nullptr) {
            MarkNodeDirty(node, GraphNodeDirtyFill);
        }
    });
    next.ForEach([&](const Guid& node, DiagnosticMark& mark) noexcept {
        const DiagnosticMark* before = diagnostics_.Find(node);
        if (before == nullptr || before->severity != mark.severity ||
            !(before->message.View() == mark.message.View())) {
            MarkNodeDirty(node, GraphNodeDirtyFill);
        }
    });
    const DiagnosticMark* const shown = hoveredNode_ ? diagnostics_.Find(*hoveredNode_) : nullptr;
    const DiagnosticMark* const now = hoveredNode_ ? next.Find(*hoveredNode_) : nullptr;
    const bool isToolTipStale =
        (shown != nullptr) != (now != nullptr) ||
        (shown != nullptr &&
         (shown->severity != now->severity || !(shown->message.View() == now->message.View())));
    diagnostics_ = Move(next);
    if (isToolTipStale) {
        RestartNodeToolTip();
    }

    RequestNestedIssueSync();
    InvalidatePaint();
    return Result<void>::Success();
}

GraphHit GraphCanvas::HitTestGraph(Vec2 panelPoint) const noexcept {
    GraphHit hit;
    if (nodeLayer_.Get() == nullptr || HitTestNodes(panelPoint, hit) ||
        HitTestArrowEnds(view_.PanelToGraph(panelPoint), hit)) {
        return hit;
    }

    return HitTestItems(panelPoint);
}

GraphHit GraphCanvas::HitTestItems(Vec2 panelPoint) const noexcept {
    GraphHit hit;
    if (nodeLayer_.Get() == nullptr || HitTestNodes(panelPoint, hit)) {
        return hit;
    }

    // 노드 밖에서만 주석과 연결선을 본다(UE SGraphPanel — 노드 위 hover가 앞선다).
    if (!HitTestComments(view_.PanelToGraph(panelPoint), hit)) {
        (void)HitTestWires(panelPoint, hit);
    }

    return hit;
}

bool GraphCanvas::HitTestNodes(Vec2 panelPoint, GraphHit& hit) const noexcept {
    const Vec2 graphPoint = view_.PanelToGraph(panelPoint);
    // 잇거나 다시 잇는 동안 연결 노드는 지나친다. 상태의 한쪽을 덮어 놓을 자리를 가리지 않게
    // 한다(GD-V169).
    const bool connecting =
        leftGesture_ == LeftGesture::Connect || leftGesture_ == LeftGesture::Relink;
    const GraphNodeElement* node = nodeLayer_->TopNodeAt(graphPoint, connecting);
    if (node == nullptr) {
        return false;
    }

    const GraphNodeContent& content = node->Content();
    hit.kind = GraphHitKind::Node;
    hit.node = content.node;
    // 테두리는 글자가 아니라 상자의 가장자리라 낮은 상세 등급에서도 핀이다(GD-V168).
    if (content.form == GraphNodeForm::Border) {
        HitTestBorder(*node, graphPoint - node->GraphPosition(), hit);
        return true;
    }

    if (content.form == GraphNodeForm::Link || view_.Detail() < GraphDetail::Medium) {
        return true;
    }

    const GraphNodeLayout& layout = node->Layout();
    const Vec2 local = graphPoint - node->GraphPosition();
    if (content.reroute) {
        // 재경유 점이다. 두 핀이 한 자리라 출력으로 본다(11.4.15절 GD-V121). 연결 drag는
        // 시작 핀과 반대 방향을 다시 고른다.
        if (!layout.outputs.IsEmpty() && BoxContains(layout.outputs[0].widget, local)) {
            hit.kind = GraphHitKind::Pin;
            hit.pin = content.outputs[0].key;
            hit.direction = nodegraph::PinDirection::Output;
        }

        return true;
    }

    // 핀 위젯 상자다(slot 여백은 노드 — UE SGraphPin geometry).
    for (usize index = 0; index < layout.inputs.Size() && index < content.inputs.Size(); ++index) {
        // 값 편집기 자리는 노드다(꺼진 편집기 누름은 노드 drag — 11.4.7절 GD-V56, 켜진 편집기는
        // 누름을 먼저 받는다).
        if (content.inputs[index].value.info.kind != nodegraph::GraphPinValueKind::None &&
            BoxContains(layout.inputs[index].editor, local)) {
            return true;
        }

        if (BoxContains(layout.inputs[index].widget, local)) {
            hit.kind = GraphHitKind::Pin;
            hit.pin = content.inputs[index].key;
            hit.direction = nodegraph::PinDirection::Input;
            return true;
        }
    }

    for (usize index = 0; index < layout.outputs.Size() && index < content.outputs.Size();
         ++index) {
        if (BoxContains(layout.outputs[index].widget, local)) {
            hit.kind = GraphHitKind::Pin;
            hit.pin = content.outputs[index].key;
            hit.direction = nodegraph::PinDirection::Output;
            return true;
        }
    }

    // 고급 핀 화살표 줄이다(11.4.11절 ME0c — 핀처럼 Medium 상세 이상).
    if (layout.hasAdvancedArrow && BoxContains(layout.advancedArrow, local)) {
        hit.kind = GraphHitKind::AdvancedArrow;
    }

    // 제목의 접는 화살표다(11.4.17절).
    if (layout.hasBodyArrow && BoxContains(layout.bodyArrow, local)) {
        hit.kind = GraphHitKind::BodyArrow;
    }

    if (layout.hasPreviewButton && BoxContains(layout.previewButton, local)) {
        hit.kind = GraphHitKind::PreviewButton;
    }

    if (layout.hasMenuButton && BoxContains(layout.menuButton, local)) {
        hit.kind = GraphHitKind::MenuButton;
    }

    if (layout.addInput.isShown && BoxContains(layout.addInput.box, local)) {
        hit.kind = GraphHitKind::AddInputButton;
    }

    if (layout.addOutput.isShown && BoxContains(layout.addOutput.box, local)) {
        hit.kind = GraphHitKind::AddOutputButton;
    }

    return true;
}

bool GraphCanvas::HitTestWires(Vec2 panelPoint, GraphHit& hit) const noexcept {
    if (wireLayer_.Get() == nullptr) {
        return false;
    }

    // 가장 가까운 선이다.
    float best = 0.0f;
    bool found = false;
    for (usize index = 0; index < wireLayer_->VisibleWireCount(); ++index) {
        const GraphWireEntry& wire = wireLayer_->VisibleWireAt(index);
        const GraphWireHover hover =
            TestWireHover(ComputeWirePath(wire.start, wire.end, wireLayer_->WireForm(),
                                          wire.startDirection, wire.endDirection),
                          panelPoint, wire.look.thickness);
        if (hover.hover && (!found || hover.distanceSquared < best)) {
            best = hover.distanceSquared;
            found = true;
            hit.kind = GraphHitKind::Wire;
            hit.edge = wire.edge;
            // 선의 시작은 출력 핀, 끝은 입력 핀이다(GD-V40 — 가까운 끝).
            hit.direction = hover.startDistanceSquared <= hover.endDistanceSquared
                                ? nodegraph::PinDirection::Output
                                : nodegraph::PinDirection::Input;
        }
    }

    return found;
}

GraphCanvas::PinSlot GraphCanvas::FindPinSlot(const GraphPinRef& pin) const noexcept {
    const NodeEntry* entry = nodes_.Find(pin.node);
    if (entry == nullptr || entry->element.Get() == nullptr) {
        return {};
    }

    const GraphNodeContent& content = entry->element->Content();
    const bool input = pin.direction == nodegraph::PinDirection::Input;
    const Array<GraphNodePinContent>& pins = input ? content.inputs : content.outputs;
    for (usize index = 0; index < pins.Size(); ++index) {
        if (pins[index].key == pin.pin) {
            return PinSlot{entry->element.Get(), index};
        }
    }

    return {};
}

bool GraphCanvas::PinHidden(const GraphPinRef& pin) const noexcept {
    const NodeEntry* entry = nodes_.Find(pin.node);
    if (entry == nullptr || entry->element.Get() == nullptr) {
        return false;
    }

    const GraphNodeContent& content = entry->element->Content();
    const bool input = pin.direction == nodegraph::PinDirection::Input;
    for (const GraphHiddenPin& hidden : input ? content.hiddenInputs : content.hiddenOutputs) {
        if (hidden.key == pin.pin) {
            return true;
        }
    }

    return false;
}

Optional<Vec2> GraphCanvas::PinEndpoint(const GraphPinRef& pin) const noexcept {
    const Optional<Vec2> endpoint = PinGraphEndpoint(pin);
    return endpoint ? Optional<Vec2>(view_.GraphToPanel(*endpoint)) : Optional<Vec2>();
}

Optional<Vec2> GraphCanvas::PinGraphEndpoint(const GraphPinRef& pin) const noexcept {
    const PinSlot slot = FindPinSlot(pin);
    if (slot.node == nullptr) {
        return {};
    }

    const GraphNodeLayout& layout = slot.node->Layout();
    const Array<GraphPinRowLayout>& rows =
        pin.direction == nodegraph::PinDirection::Input ? layout.inputs : layout.outputs;
    if (slot.index >= rows.Size()) {
        return {};
    }

    return slot.node->GraphPosition() + rows[slot.index].endpoint;
}

usize GraphCanvas::WireCount() const noexcept {
    return wireLayer_.Get() != nullptr ? wireLayer_->WireCount() : 0;
}

Optional<GraphWireLook>
GraphCanvas::PaintedWireLook(const nodegraph::GraphEdge& edge) const noexcept {
    const GraphWireEntry* wire =
        wireLayer_.Get() != nullptr ? static_cast<const GraphWireLayer&>(*wireLayer_).FindWire(edge)
                                    : nullptr;
    if (wire == nullptr || !wire->paintedOnce) {
        return {};
    }

    return wire->painted;
}

uint64 GraphCanvas::WireSegmentBuildCount() const noexcept {
    return wireLayer_.Get() != nullptr ? wireLayer_->SegmentBuildCount() : 0;
}

void GraphCanvas::SetHover(const Optional<GraphPinRef>& pin,
                           const Optional<nodegraph::GraphEdge>& wire) noexcept {
    const bool sameWire = static_cast<bool>(wire) == static_cast<bool>(hoveredWire_) &&
                          (!wire || SameGraphEdgeEnds(*wire, *hoveredWire_));
    if (!(pin == hoveredPin_) || !sameWire) {
        const bool pinChanged = !(pin == hoveredPin_);
        hoveredPin_ = pin;
        hoveredWire_ = wire;
        InvalidatePaint();
        if (pinChanged) {
            UpdatePinCues(false);
        }

        UpdateToolTip();
    }

    UpdateEmphasis();
}

void GraphCanvas::UpdateEmphasis() noexcept {
    if (wireLayer_.Get() == nullptr) {
        return;
    }

    const auto follow = [this](const GraphPinRef& pin, Array<GraphPinRef>& out) noexcept {
        if (auto collected = CollectEmphasisPins(pin, out); !collected) {
            Log::Warning(LogGraphView, "A graph canvas could not follow a pin's wires ({Error})",
                         ErrorCodeName(collected.Error()));
            out.Clear();
        }
    };

    GraphWireEmphasis emphasis;
    Array<GraphPinRef> pins(allocator_);
    if (hoveredPin_) {
        follow(*hoveredPin_, pins);
    } else if (hoveredWire_) {
        emphasis.wire = hoveredWire_;
    }

    // 표시한 핀의 연결선은 기다림 없이 강조한다(11.4.15절 GD-V129 — UE MarkedPin).
    if (markedPin_) {
        Array<GraphPinRef> marked(allocator_);
        follow(*markedPin_, marked);
        emphasis.immediate = !marked.IsEmpty();
        if (auto appended = pins.TryAppend(marked.View()); !appended) {
            Log::Warning(LogGraphView, "A graph canvas could not follow a pin's wires ({Error})",
                         ErrorCodeName(appended.Error()));
        }
    }

    emphasis.pins = pins.View();
    wireLayer_->SetEmphasis(emphasis, Visuals().HoverDeemphasisDarkFraction(nodesDomain_));
}

Optional<Box2<float>> GraphCanvas::NodeBounds(Guid node) const noexcept {
    const NodeEntry* entry = nodes_.Find(node);
    if (entry == nullptr || entry->element.Get() == nullptr) {
        return {};
    }

    const Vec2 size = entry->element->Layout().size;
    if (size.x <= 0.0f || size.y <= 0.0f) {
        return {};
    }

    const Vec2 position = entry->element->GraphPosition();
    return Box2<float>(position, position + size);
}

usize GraphCanvas::NodeElementCount() const noexcept {
    return nodeLayer_.Get() != nullptr ? nodeLayer_->NodeCount() : 0;
}

const GraphNodeElement* GraphCanvas::NodeElementAt(usize index) const noexcept {
    if (nodeLayer_.Get() == nullptr || index >= nodeLayer_->NodeCount()) {
        return nullptr;
    }

    return nodeLayer_->NodeAt(index);
}

const GraphNodeElement* GraphCanvas::FindNodeElement(Guid node) const noexcept {
    const NodeEntry* entry = nodes_.Find(node);
    return entry != nullptr ? entry->element.Get() : nullptr;
}

bool GraphCanvas::IsNodeInView(Guid node) const noexcept {
    const GraphNodeElement* element = FindNodeElement(node);
    if (element == nullptr || nodeLayer_.Get() == nullptr) {
        return false;
    }

    for (const SharedPtr<ui::Element>& shown : nodeLayer_->VisibleNodes()) {
        if (shown.Get() == element) {
            return true;
        }
    }

    return false;
}

const GraphVisualRegistry& GraphCanvas::Visuals() const noexcept {
    return visuals_.Get() != nullptr ? *visuals_ : defaultVisuals_;
}

void GraphCanvas::RequestNodeRebuild() noexcept {
    nodeRebuildPending_ = true;
    dirtyNodes_.Clear();
    edgeOps_.Clear();
    RequestCommentSync();
    InvalidateArrangement();
    InvalidatePaint();
}

void GraphCanvas::SyncReadOnly() noexcept {
    if (model_.Get() != nullptr && !(nodesGraph_ == Guid{}) && nodesReadOnly_ != IsReadOnly()) {
        RequestNodeRebuild();
    }
}

void GraphCanvas::RecordEdge(const nodegraph::GraphChange& change, bool added) noexcept {
    if (nodeRebuildPending_) {
        return;
    }

    if (edgeOps_.Size() >= GraphCanvasMaxPendingEdges) {
        RequestNodeRebuild();
        return;
    }

    PendingEdge op;
    op.added = added;
    op.edge.toNode = change.node;
    op.edge.toPin = change.pin;
    op.edge.fromNode = change.other;
    op.edge.fromPin = change.otherPin;
    if (auto pushed = edgeOps_.TryPushBack(op); !pushed) {
        // 바뀐 간선을 기억하지 못하면 전부 다시 만든다(놓치면 연결 표시가 어긋난다).
        Log::Warning(LogGraphView,
                     "A graph canvas could not record a changed edge ({Error}); rebuilding all",
                     ErrorCodeName(pushed.Error()));
        RequestNodeRebuild();
    }
}

void GraphCanvas::MarkNodeDirty(Guid node, uint8 flags) noexcept {
    if (nodeRebuildPending_) {
        return;
    }

    if (dirtyNodes_.Count() >= GraphCanvasMaxDirtyNodes && !dirtyNodes_.Contains(node)) {
        RequestNodeRebuild();
        return;
    }

    auto added = dirtyNodes_.FindOrAdd(Guid(node), uint8(0));
    if (!added) {
        // 바뀐 노드를 기억하지 못하면 전부 다시 만든다(놓치면 화면이 문서와 어긋난다).
        Log::Warning(LogGraphView,
                     "A graph canvas could not record a changed node ({Error}); rebuilding all",
                     ErrorCodeName(added.Error()));
        RequestNodeRebuild();
        return;
    }

    *added.Value().value |= flags;
    InvalidateArrangement();
}

void GraphCanvas::ClearNodes() noexcept {
    if (nodeLayer_.Get() != nullptr) {
        nodeLayer_->ClearNodes();
    }

    if (wireLayer_.Get() != nullptr) {
        wireLayer_->ClearWires();
    }

    if (arrowLayer_.Get() != nullptr) {
        arrowLayer_->ClearArrows();
        arrowLayer_->SetEmphasis({}, false, 0.0f);
    }

    if (captionLayer_.Get() != nullptr) {
        captionLayer_->ClearCaptions();
    }

    if (nodeMarkLayer_.Get() != nullptr) {
        nodeMarkLayer_->Clear();
    }

    SetHoverNodeMark({});
    hasCaptions_ = false;
    arrowsStale_ = false;
    arrowLooksStale_ = false;
    relatedNodes_.Clear();
    nodes_.Clear();
    staleWireNodes_.Clear();
    staleLookNodes_.Clear();
    staleWiresAll_ = false;
    staleLooksAll_ = false;
    connectDimmed_.Clear();
    nodesGraph_ = Guid{};
    SetHover({}, {});
    hoveredNode_.Reset();
    // 핀의 툴팁은 SetHover가 뗐다. 노드의 툴팁도 옛 그래프의 것이다.
    RestartNodeToolTip();
    // 화살표 줄 바탕 기억도 지운다. 누르는 중이면 남겨 다시 만든 Element에
    // 되건다(RestoreButtonLook).
    if (leftGesture_ != LeftGesture::ButtonPress) {
        lookNode_.Reset();
        lookState_ = GraphAdvancedArrowState::Normal;
    }
}

void GraphCanvas::SyncNodes() noexcept {
    if (nodeLayer_.Get() == nullptr) {
        return;
    }

    if (model_.Get() == nullptr || graph_ == Guid{}) {
        if (nodeLayer_->NodeCount() > 0 || !nodes_.IsEmpty()) {
            ClearNodes();
        }

        nodeRebuildPending_ = false;
        dirtyNodes_.Clear();
        edgeOps_.Clear();
        return;
    }

    if (!(nodesGraph_ == graph_)) {
        nodeRebuildPending_ = true;
    }

    // 아래에서 노드를 채우기 전에 센다.
    SyncNestedIssues();

    if (!nodeRebuildPending_ && dirtyNodes_.IsEmpty() && edgeOps_.IsEmpty() &&
        !pinPresentationPending_) {
        return;
    }

    auto read = model_->Read();
    if (!read) {
        // 모은 변경은 남긴다(다시 읽을 수 있으면 다음 배치가 반영한다).
        Log::Warning(LogGraphView,
                     "A graph canvas could not read its model to sync nodes ({Error})",
                     ErrorCodeName(read.Error()));
        return;
    }

    const nodegraph::Graph* graph = FindGraph(read.Value().Document(), graph_);
    if (graph == nullptr) {
        // 그래프 확인(ResolveGraph)이 다음 배치에서 옮긴다.
        ClearNodes();
        nodeRebuildPending_ = false;
        dirtyNodes_.Clear();
        edgeOps_.Clear();
        return;
    }

    pinPresentationPending_ = false;
    const bool presentationChanged =
        pinPresenter_ && pinPresenter_->Update(read.Value().View(), graph_);
    if (presentationChanged) {
        onPresentationChanged_.ExecuteIfBound();
    }

    if (presentationChanged && !nodeRebuildPending_) {
        MarkAllNodesDirty();
        // 끄는 연결의 시작 핀이 숨었을 수 있고, 떠 있는 툴팁의 글이 바뀌었을 수 있다.
        connectStale_ = connectStale_ || leftGesture_ == LeftGesture::Connect;
        pinPresentationChanged_ = true;
    }

    if (!nodeRebuildPending_ && dirtyNodes_.IsEmpty() && edgeOps_.IsEmpty()) {
        return;
    }

    const bool rebuild = nodeRebuildPending_;
    nodeRebuildPending_ = false;
    Result<void> synced =
        rebuild ? RebuildNodes(read.Value(), *graph) : ApplyDirtyNodes(read.Value(), *graph);
    dirtyNodes_.Clear();
    edgeOps_.Clear();
    if (!synced) {
        // 일부만 반영된 상태는 믿지 않는다 — 다음 배치에서 전부 다시 만든다.
        Log::Warning(LogGraphView, "A graph canvas could not sync its nodes ({Error})",
                     ErrorCodeName(synced.Error()));
        ClearNodes();
        nodeRebuildPending_ = true;
        return;
    }

    ValidateMark();
}

Result<void> GraphCanvas::RebuildNodes(const GraphViewRead& read,
                                       const nodegraph::Graph& graph) noexcept {
    ClearNodes();
    ++nodeRebuildCount_;
    nodesGraph_ = graph.id;
    nodesReadOnly_ = IsReadOnly();
    nodesDomain_ = read.Document().domain;
    const nodegraph::GraphLayout* layout = FindGraphLayout(read.Layout(), graph.id);
    if (auto reserved = nodes_.Reserve(graph.nodes.Size()); !reserved) {
        return reserved;
    }

    for (const nodegraph::GraphNode& node : graph.nodes) {
        auto element = SharedPtr<GraphNodeElement>::TryMake(allocator_, allocator_, shaper_);
        if (!element) {
            return Result<void>::Failure(element.Error());
        }

        NodeEntry entry(allocator_);
        entry.element = element.Value();
        if (auto inserted = nodes_.Insert(Guid(node.id), Move(entry)); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    if (wireLayer_.Get() != nullptr) {
        if (auto reserved = wireLayer_->ReserveWires(graph.edges.Size()); !reserved) {
            return reserved;
        }
    }

    // 인접 표와 연결선 표다(간선 한 번 훑기 — O(N + E)).
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (wireLayer_.Get() != nullptr) {
            if (auto added = wireLayer_->AddWire(edge); !added) {
                return added;
            }
        }

        if (NodeEntry* to = nodes_.Find(edge.toNode)) {
            if (auto pushed = to->edgesIn.TryPushBack(edge); !pushed) {
                return pushed;
            }
        }

        if (NodeEntry* from = nodes_.Find(edge.fromNode)) {
            if (auto pushed = from->edgesOut.TryPushBack(edge); !pushed) {
                return pushed;
            }
        }
    }

    const nodegraph::GraphReadView view = read.View();
    for (const nodegraph::GraphNode& node : graph.nodes) {
        NodeEntry* entry = nodes_.Find(node.id);
        if (entry == nullptr) {
            continue;
        }

        if (auto filled = FillNode(read, graph, node, FindNodeLayout(layout, node.id), *entry);
            !filled) {
            return filled;
        }

        if (auto inserted = nodeLayer_->InsertNode(node.id, entry->element); !inserted) {
            return inserted;
        }
    }

    staleLooksAll_ = true;
    staleWiresAll_ = true;
    UpdateWireLooks();
    RestoreButtonLook();
    return Result<void>::Success();
}

Result<void> GraphCanvas::ApplyDirtyNodes(const GraphViewRead& read,
                                          const nodegraph::Graph& graph) noexcept {
    const nodegraph::GraphLayout* layout = FindGraphLayout(read.Layout(), graph.id);
    if (!(nodesDomain_ == read.Document().domain)) {
        nodesDomain_ = read.Document().domain;
        staleLooksAll_ = true;
    }

    // 1. 지운 노드를 뺀다.
    dirtyNodes_.ForEach([&](const Guid& id, uint8& flags) noexcept {
        if (FindGraphNode(graph, id) != nullptr) {
            return;
        }

        if (const NodeEntry* entry = nodes_.Find(id)) {
            arrowsStale_ = arrowsStale_ || entry->element->Content().form != GraphNodeForm::Box;
            nodeLayer_->RemoveNode(id);
            (void)nodes_.Erase(id);
        }

        flags = 0;
    });

    // 2. 더한 노드를 넣는다(노드 층이 id 순 자리를 찾는다).
    Result<void> failed = Result<void>::Success();
    dirtyNodes_.ForEach([&](const Guid& id, uint8& flags) noexcept {
        if (!failed || flags == 0 || nodes_.Contains(id)) {
            return;
        }

        auto element = SharedPtr<GraphNodeElement>::TryMake(allocator_, allocator_, shaper_);
        if (!element) {
            failed = Result<void>::Failure(element.Error());
            return;
        }

        NodeEntry added(allocator_);
        added.element = element.Value();
        if (auto inserted = nodes_.Insert(Guid(id), Move(added)); !inserted) {
            failed = Result<void>::Failure(inserted.Error());
            return;
        }

        if (auto placed = nodeLayer_->InsertNode(id, element.Value()); !placed) {
            failed = Result<void>::Failure(placed.Error());
            return;
        }

        flags |= GraphNodeDirtyFill;
    });

    if (!failed) {
        return failed;
    }

    // 3. 모은 간선 더하기·빼기를 인접 표에 차례로 반영한다(통지가 양 끝 노드·핀을 다 준다).
    if (auto applied = ApplyEdgeOps(); !applied) {
        return applied;
    }

    // 4. 다시 채우기와 다시 놓기다.
    const nodegraph::GraphReadView view = read.View();
    dirtyNodes_.ForEach([&](const Guid& id, uint8& flags) noexcept {
        if (!failed || flags == 0) {
            return;
        }

        const nodegraph::GraphNode* node = FindGraphNode(graph, id);
        NodeEntry* entry = nodes_.Find(id);
        if (node == nullptr || entry == nullptr || entry->element.Get() == nullptr) {
            return;
        }

        const nodegraph::NodeLayout* nodeLayout = FindNodeLayout(layout, id);
        bool fill = (flags & GraphNodeDirtyFill) != 0;
        if (!fill && (flags & GraphNodeDirtyLayout) != 0) {
            fill = LayoutContentChanged(nodeLayout, entry->showAdvanced, entry->collapsed,
                                        entry->bubbleVisible, entry->bubble.View());
        }

        if (fill) {
            // 자리만 바뀐 노드는 색이 그대로다.
            MarkLooksStale(id);
            MarkWiresStale(id);
            failed = FillNode(read, graph, *node, nodeLayout, *entry);
        } else if (nodeLayout != nullptr && entry->element->Content().form != GraphNodeForm::Link) {
            entry->element->SetGraphPosition(nodeLayout->position);
        }
    });

    if (!failed) {
        return failed;
    }

    UpdateWireLooks();
    ValidateHover();
    return Result<void>::Success();
}

Result<void> GraphCanvas::ApplyEdgeOps() noexcept {
    auto erase = [](Array<nodegraph::GraphEdge>& edges, const nodegraph::GraphEdge& edge) noexcept {
        for (usize index = 0; index < edges.Size(); ++index) {
            if (SameGraphEdgeEnds(edges[index], edge)) {
                (void)edges.TryRemoveAt(index);
                return;
            }
        }
    };

    auto insert = [](Array<nodegraph::GraphEdge>& edges,
                     const nodegraph::GraphEdge& edge) noexcept -> Result<void> {
        for (const nodegraph::GraphEdge& existing : edges) {
            if (SameGraphEdgeEnds(existing, edge)) {
                return Result<void>::Success();
            }
        }

        return edges.TryPushBack(edge);
    };

    for (const PendingEdge& op : edgeOps_) {
        // 양 끝에 닿은 선은 재경유의 색과 방향도 바뀔 수 있다.
        const Guid ends[] = {op.edge.fromNode, op.edge.toNode};
        for (const Guid& end : ends) {
            MarkLooksStale(end);
            MarkWiresStale(end);
        }

        NodeEntry* to = nodes_.Find(op.edge.toNode);
        NodeEntry* from = nodes_.Find(op.edge.fromNode);
        const auto shaped = [](const NodeEntry* entry) noexcept {
            return entry != nullptr && entry->element->Content().form != GraphNodeForm::Box;
        };
        arrowsStale_ = arrowsStale_ || shaped(from) || shaped(to);
        if (!op.added) {
            if (wireLayer_.Get() != nullptr) {
                wireLayer_->RemoveWire(op.edge);
            }

            if (to != nullptr) {
                erase(to->edgesIn, op.edge);
            }

            if (from != nullptr) {
                erase(from->edgesOut, op.edge);
            }

            continue;
        }

        if (wireLayer_.Get() != nullptr) {
            if (auto added = wireLayer_->AddWire(op.edge); !added) {
                return added;
            }
        }

        if (to != nullptr) {
            if (auto pushed = insert(to->edgesIn, op.edge); !pushed) {
                return pushed;
            }
        }

        if (from != nullptr) {
            if (auto pushed = insert(from->edgesOut, op.edge); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

void GraphCanvas::ValidateHover() noexcept {
    Optional<GraphPinRef> pin = hoveredPin_;
    if (pin && FindPinSlot(*pin).node == nullptr) {
        pin.Reset();
    }

    Optional<nodegraph::GraphEdge> wire = hoveredWire_;
    if (wire && (wireLayer_.Get() == nullptr ||
                 static_cast<const GraphWireLayer&>(*wireLayer_).FindWire(*wire) == nullptr)) {
        wire.Reset();
    }

    // 남은 핀의 연결 여부가 바뀌었을 수 있어 강조 대상도 다시 정한다.
    SetHover(pin, wire);
    if (pinPresentationChanged_) {
        pinPresentationChanged_ = false;
        if (hoveredPin_) {
            UpdateToolTip();
        }
    }

    // 다시 만든 노드 Element에도 hover 테두리를 맞춘다(노드가 사라졌으면 지운다).
    const Optional<Guid> node = hoveredNode_;
    hoveredNode_.Reset();
    SetHoverNode(node);
    RestoreButtonLook();
}

void GraphCanvas::SetHoverNode(const Optional<Guid>& node) noexcept {
    if (node == hoveredNode_) {
        return;
    }

    if (hoveredNode_) {
        if (NodeEntry* entry = nodes_.Find(*hoveredNode_);
            entry != nullptr && entry->element.Get() != nullptr) {
            entry->element->SetHovered(false);
        }
    }

    hoveredNode_ = node;
    MarkArrowLooksStale();
    if (!hoveredNode_) {
        FollowNodeToolTip();
        return;
    }

    NodeEntry* entry = nodes_.Find(*hoveredNode_);
    if (entry == nullptr || entry->element.Get() == nullptr) {
        hoveredNode_.Reset();
        FollowNodeToolTip();
        return;
    }

    entry->element->SetHovered(true);
    FollowNodeToolTip();
}

Result<void> GraphCanvas::FillNode(const GraphViewRead& read, const nodegraph::Graph& graph,
                                   const nodegraph::GraphNode& node,
                                   const nodegraph::NodeLayout* layout, NodeEntry& entry) noexcept {
    const nodegraph::GraphReadView view = read.View();
    const StringView graphTitle = ReadCollapsedGraphTitle(view, read.Layout(), node);
    entry.hasGraphTitle = view.Registry().IsCollapsed(node.type);
    entry.element->SetSelected(ShownSelected(node.id));
    entry.element->SetPreviewed(node.id == previewedNode_);
    entry.showAdvanced = layout != nullptr && layout->showAdvanced;
    entry.collapsed = layout == nullptr || layout->collapsed;
    entry.bubbleVisible = layout != nullptr && layout->bubbleVisible;
    if (auto copied =
            entry.bubble.TryAssign(layout != nullptr ? layout->bubble.View() : StringView());
        !copied) {
        return copied;
    }

    const DiagnosticMark* mark = diagnostics_.Find(node.id);
    const NestedIssues* nested = nestedIssues_.Find(node.id);
    const GraphNodeContentInput input{
        view,
        graph,
        node,
        layout,
        Visuals(),
        pinVisibility_,
        entry.edgesIn.View(),
        entry.edgesOut.View(),
        mark != nullptr ? mark->severity : nodegraph::GraphDiagnosticSeverity::Info,
        mark != nullptr ? mark->message.View() : StringView(),
        IsReadOnly(),
        pinPresenter_.Get(),
        bodySource_.Get(),
        onPreviewNode_.IsBound(),
        IsUnused(node.id),
        controls_.Get(),
        innerPins_.Get(),
        nested != nullptr ? nested->count : 0u,
        nested != nullptr ? nested->severity : nodegraph::GraphDiagnosticSeverity::Info,
        liveContentSource_.Get(),
        graphTitle};
    GraphNodeContent content(allocator_);
    if (auto built = BuildGraphNodeContent(allocator_, input, content); !built) {
        // 부른 쪽(SyncNodes)이 로그를 남기고 다음 배치에서 전부 다시 만든다.
        return built;
    }

    LogPinValueIssues(content);
    entry.element->SetPinValueHost(this, platform_);
    entry.element->SetInnerPinHost(this);

    if (content.issue == GraphNodeIssue::PinsFailed && !loggedPinFailures_.Contains(node.id)) {
        (void)loggedPinFailures_.Insert(Guid(node.id), true);
        Log::Error(LogGraphView, "Graph node {Node} pins could not be computed ({Error})", node.id,
                   ErrorCodeName(content.pinsError));
    }

    if (content.formMismatch && !loggedFormMismatches_.Contains(node.id)) {
        (void)loggedFormMismatches_.Insert(Guid(node.id), true);
        Log::Warning(LogGraphView,
                     "Graph node {Node} has pins that its registered shape cannot show; it is "
                     "shown as a box",
                     node.id);
    }

    FillNodeBody(node.id, content.bodyShown, *entry.element);
    FillNodeLiveContent(node.id, content.liveSize.y > 0.0f, *entry.element);
    // 다시 채운 노드의 상태는 그대로다. 새 노드에만 묻는다.
    const bool isNew = entry.element->FillRevision() == 0;

    // 화살표의 묶음은 꼴과 차례에서 나온다.
    const GraphNodeContent& before = entry.element->Content();
    const bool shaped = before.form != GraphNodeForm::Box || content.form != GraphNodeForm::Box;
    arrowsStale_ =
        arrowsStale_ ||
        (shaped && (before.form != content.form || before.disabled != content.disabled ||
                    before.presentation.order != content.presentation.order ||
                    before.presentation.translucent != content.presentation.translucent));
    // 연결 노드의 자리는 PlaceLinks가 정한다.
    if (content.form != GraphNodeForm::Link) {
        entry.element->SetGraphPosition(layout != nullptr ? layout->position : Vec2{});
    }

    // 레이블 셰이핑 실패는 노드 하나의 글자 문제다 — 내용(적중 id·핀)은 이미 들어 있어 노드는
    // 남기고 원인만 알린다.
    if (auto filled = entry.element->SetContent(Move(content), nodeStyle_); !filled) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not shape the labels of node {Node} ({Error})", node.id,
                     ErrorCodeName(filled.Error()));
    }

    // 다시 채우면 흐림이 지워진다. 연결 drag 중이면 배치가 이 노드를 다시 정한다(GD-V29).
    entry.dimEpoch = 0;
    if (isNew && activitySource_) {
        (void)ApplyNodeActivity(node.id, activitySource_->Activity(node), entry);
    }

    ApplyNodeOpacity(node.id, entry);
    return Result<void>::Success();
}

} // namespace rocks::editor
