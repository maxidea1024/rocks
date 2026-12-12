#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphFit.h>
#include <UiCore/InputMetrics.h>
#include <UiCore/LineStyle.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Application/Application.h>

namespace rocks::editor {

namespace {

// 캔버스의 기본 크기다(부모가 크기를 주지 않을 때 — 그래프 화면은 보통 채움 자리에 놓인다).
constexpr Vec2 GraphCanvasDefaultSize{640.0f, 480.0f};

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

float Length(Vec2 value) noexcept {
    return math::Sqrt(value.x * value.x + value.y * value.y);
}

} // namespace

GraphCanvas::GraphCanvas(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator), states_(allocator), gridLines_(allocator) {
    SetClipToBounds(true);
}

GraphCanvas::~GraphCanvas() noexcept {
    if (model_.Get() != nullptr) {
        model_->RemoveListener(*this);
    }
}

Result<void> GraphCanvas::SetModel(const SharedPtr<GraphViewModel>& model) noexcept {
    if (model_.Get() != nullptr) {
        model_->RemoveListener(*this);
    }

    model_ = SharedPtr<GraphViewModel>();
    states_.Clear();
    graph_ = Guid{};
    view_ = GraphViewTransform{};
    fitPending_ = false;
    graphCheckPending_ = false;
    panning_ = false;
    InvalidateArrangement();
    InvalidatePaint();
    if (model.Get() == nullptr) {
        return Result<void>::Success();
    }

    if (auto added = model->AddListener(*this); !added) {
        return added;
    }

    model_ = model;
    auto read = model_->Read();
    if (!read) {
        // 닫힌 모델·읽지 못하는 세션이다 — 빈 캔버스로 둔다(다시 읽을 수 있으면 배치가 맞춘다).
        Log::Warning(LogGraphView, "A graph canvas could not read its model ({Error})",
                     ErrorCodeName(read.Error()));
        graphCheckPending_ = true;
        return Result<void>::Success();
    }

    graph_ = read.Value().Document().mainGraph;
    fitPending_ = true;
    return Result<void>::Success();
}

Result<void> GraphCanvas::SetGraph(Guid graph) noexcept {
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

    // 아직 맞추지 않은 보기는 저장하지 않는다(다시 오면 처음처럼 전체 보기).
    if (!(graph_ == Guid{}) && !fitPending_) {
        if (auto stored = states_.Store(graph_, view_); !stored) {
            return stored;
        }
    }

    if (!(parent == Guid{})) {
        if (auto parented = states_.SetParent(graph, parent); !parented) {
            return parented;
        }
    }

    graph_ = graph;
    if (Optional<GraphViewTransform> saved = states_.Find(graph)) {
        fitPending_ = false;
        SetView(*saved);
    } else {
        fitPending_ = true;
        InvalidateArrangement();
        InvalidatePaint();
    }

    return Result<void>::Success();
}

void GraphCanvas::SetView(const GraphViewTransform& view) noexcept {
    // 사용자가 정한 보기가 대기 중인 첫 전체 보기보다 앞선다.
    fitPending_ = false;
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

Vec2 GraphCanvas::ComputeDesiredSize(float) const noexcept {
    return GraphCanvasDefaultSize;
}

Result<void> GraphCanvas::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (graphCheckPending_) {
        graphCheckPending_ = false;
        ResolveGraph();
    }

    // 처음 보는 그래프는 크기가 정해진 뒤 전체 보기다(노드가 없으면 기본 보기 그대로). 배치 중이라
    // 다시 배치를 요청하지 않고 보기만 바꾼 뒤 알린다.
    if (fitPending_ && geometry.size.x > 0.0f && geometry.size.y > 0.0f) {
        fitPending_ = false;
        if (Optional<GraphViewTransform> fitted = ComputeFit(geometry.size)) {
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

    return Result<void>::Success();
}

Result<void> GraphCanvas::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    const ui::Geometry& geometry = GetGeometry();
    auto painted = list.TryAddBrush(geometry.MakeChild(geometry.size, {}, {}, {}), SolidBrush(),
                                    list.Theme().Get(style_.background), layer);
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

    switch (event.type) {
    case ui::PointerEventType::Wheel: {
        const int32 steps = GraphWheelSteps(event.wheel);
        if (steps == 0) {
            return {.handled = true};
        }

        fitPending_ = false;
        (void)view_.ZoomAbout(*local, steps, ControlDown(event.userId));
        ViewChanged();
        return {.handled = true};
    }
    case ui::PointerEventType::Down:
        if (event.button != input::MouseButton::Right || panning_) {
            break;
        }

        // UE: 오른쪽 버튼은 바로 capture·고정밀 이동(커서 잠금)이고 움직이면 pan이다.
        panning_ = true;
        panGraphPoint_ = view_.PanelToGraph(*local);
        panTravel_ = 0.0f;
        panLastWindow_ = event.position;
        return {.handled = true, .capture = true, .lockCursor = true};
    case ui::PointerEventType::Move: {
        if (!panning_) {
            break;
        }

        const Vec2 windowDelta = event.hasDelta ? event.delta : event.position - panLastWindow_;
        panLastWindow_ = event.position;
        panTravel_ += Length(windowDelta);
        // 창 이동량을 로컬 이동량으로 바꾼다(부모 배율·회전).
        const Optional<Vec2> from = Local(event.position);
        const Optional<Vec2> to = Local(event.position + windowDelta);
        if (from && to && !(windowDelta.x == 0.0f && windowDelta.y == 0.0f)) {
            fitPending_ = false;
            view_.Pan(*to - *from);
            ViewChanged();
        }

        return {.handled = true};
    }
    case ui::PointerEventType::Up: {
        if (!panning_ || event.button != input::MouseButton::Right) {
            break;
        }

        panning_ = false;
        ui::PointerReply reply{.handled = true, .releaseCapture = true};
        if (panTravel_ <= ui::PointerDragThreshold) {
            // 움직이지 않은 오른쪽 클릭은 문맥 메뉴다(UE SGraphPanel dead zone).
            onContextMenu_.ExecuteIfBound(panGraphPoint_);
            return reply;
        }

        // 누른 그래프 점의 지금 자리(패널 안으로 자름)에 커서를 둔다(UE SoftwareCursorPosition).
        const Vec2 size = GetGeometry().size;
        const Vec2 panel = view_.GraphToPanel(panGraphPoint_);
        const Vec2 clamped{math::Clamp(panel.x, 0.0f, size.x), math::Clamp(panel.y, 0.0f, size.y)};
        reply.releaseCursorAt = GetGeometry().render.Apply(clamped);
        return reply;
    }
    default:
        break;
    }

    return Element::OnPointerEvent(event);
}

void GraphCanvas::OnPointerCaptureLost(ui::PointerSource source, uint32 user,
                                       uint32 pointer) noexcept {
    panning_ = false;
    Element::OnPointerCaptureLost(source, user, pointer);
}

void GraphCanvas::OnModelChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept {
    (void)own;
    for (const nodegraph::GraphChange& change : batch.changes) {
        if ((change.kind == nodegraph::GraphChangeKind::GraphRemoved && change.graph == graph_) ||
            change.kind == nodegraph::GraphChangeKind::DocumentReloaded) {
            graphCheckPending_ = true;
            InvalidateArrangement();
            break;
        }
    }

    InvalidatePaint();
}

void GraphCanvas::OnModelClosed() noexcept {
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
    InvalidateArrangement();
    InvalidatePaint();
    onViewChanged_.ExecuteIfBound(view_);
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

    // 사라진 그래프의 보기는 버린다(같은 id가 다시 생기면 처음처럼 전체 보기).
    states_.Remove(graph_);
    graph_ = Guid{};
    if (next == Guid{}) {
        return;
    }

    if (auto moved = SetGraph(next); !moved) {
        Log::Warning(LogGraphView, "A graph canvas could not return to a remaining graph ({Error})",
                     ErrorCodeName(moved.Error()));
    }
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

        // 크기를 모르는 노드는 위치 점이다(NG5b부터 측정 상자).
        for (const nodegraph::NodeLayout& node : layout.nodes) {
            const Vec2 size{math::Max(node.size.x, 0.0f), math::Max(node.size.y, 0.0f)};
            if (auto pushed = out.TryPushBack(Box2<float>(
                    node.position, {node.position.x + size.x, node.position.y + size.y}));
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

} // namespace rocks::editor
