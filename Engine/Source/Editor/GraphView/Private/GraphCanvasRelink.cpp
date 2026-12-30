#include "GraphArrowLayer.h"
#include "GraphConnectFeedback.h"
#include "GraphLinkPlacement.h"
#include "GraphOverlayLayer.h"
#include "GraphViewLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Loc.h>
#include <NodeGraphTools/GraphRelink.h>

// 화살표의 끝을 끌어 다시 잇는 몸짓이다(Docs/Design/NodeGraph 11.4.23절 GD-V173 — UE
// FStateMachineConnectionDrawingPolicy의 relink 손잡이). 놓을 때까지 문서를 바꾸지 않는다.

namespace rocks::editor {

namespace graph_canvas_relink {

// 끌고 있는 것과 새 끝을 도구가 받는 모양으로 바꾼다. links는 drag의 목록을 빌린다.
nodegraph::GraphRelink RelinkTo(Guid graph, const GraphArrowEnd& end, Span<const Guid> links,
                                const nodegraph::GraphEdge& edge,
                                const GraphPinRef& target) noexcept {
    nodegraph::GraphRelink relink;
    relink.graph = graph;
    relink.links = links;
    relink.edge = edge;
    relink.movesTarget = end.head;
    relink.newEnd = nodegraph::PinRef{target.node, target.pin};
    return relink;
}

Text RelinkText(usize count) noexcept {
    if (count > 1) {
        return Loc("GraphView.ConnectFeedback.RelinkMany", "Move {Count} connections")
            .Format({{"Count", count}});
    }

    return ConnectMessageText(GraphConnectMessage::Relink);
}

} // namespace graph_canvas_relink

bool GraphCanvas::HitTestArrowEnds(Vec2 graphPoint, GraphHit& hit) const noexcept {
    if (arrowLayer_.Get() == nullptr || leftGesture_ != LeftGesture::None || !WiresEditable()) {
        return false;
    }

    float nearest = GraphArrowGrabRadius * GraphArrowGrabRadius;
    bool found = false;
    const auto look = [&](const GraphArrowEntry& arrow, Vec2 at, bool head) noexcept {
        const float distance = DistanceSquared(at, graphPoint);
        // 거리가 같으면 먼저 본 머리가 이긴다.
        if (distance > nearest || (found && !(distance < nearest))) {
            return;
        }

        nearest = distance;
        found = true;
        hit.kind = GraphHitKind::ArrowEnd;
        hit.arrow = GraphArrowEnd{arrow.from, arrow.to, !arrow.links.IsEmpty(), head};
    };
    for (const bool head : {true, false}) {
        for (const GraphArrowEntry& arrow : arrowLayer_->Arrows()) {
            if (arrow.placed) {
                look(arrow, head ? arrow.shape.tip : arrow.shape.start, head);
            }
        }
    }

    return found;
}

void GraphCanvas::SetHoverArrowEnd(const Optional<GraphArrowEnd>& end) noexcept {
    if (arrowLayer_.Get() != nullptr) {
        arrowLayer_->SetHandle(end);
    }
}

bool GraphCanvas::PressArrowEnd(const ui::PointerEvent& event, const GraphArrowEnd& end,
                                Vec2 local) noexcept {
    // 보조 키는 고르기와 자르기의 것이다.
    if (ControlDown(event.userId) || ShiftDown(event.userId) || AltDown(event.userId)) {
        return false;
    }

    const GraphArrowEntry* arrow = arrowLayer_->FindArrow(end.from, end.to, end.linked);
    if (arrow == nullptr) {
        return false;
    }

    RelinkDrag drag(allocator_);
    drag.end = end;
    // 고른 연결 노드만 옮긴다. 고른 것이 없으면 모두다.
    bool anySelected = false;
    for (const GraphPlacedLink& link : arrow->links) {
        anySelected = anySelected || selection_.Contains(link.node);
    }

    for (const GraphPlacedLink& link : arrow->links) {
        if (anySelected && !selection_.Contains(link.node)) {
            continue;
        }

        if (auto added = drag.links.TryPushBack(Guid(link.node)); !added) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not start to move a connection "
                         "({Error})",
                         ErrorCodeName(added.Error()));
            return false;
        }
    }

    if (!end.linked) {
        const NodeEntry* from = nodes_.Find(end.from);
        const nodegraph::GraphEdge* found = nullptr;
        for (usize index = 0; from != nullptr && index < from->edgesOut.Size(); ++index) {
            found = from->edgesOut[index].toNode == end.to ? &from->edgesOut[index] : found;
        }

        if (found == nullptr) {
            return false;
        }

        drag.edge = *found;
    }

    RecordPress(event);
    leftGesture_ = LeftGesture::Relink;
    relink_ = Optional<RelinkDrag>(Move(drag));
    connectCursor_ = local;
    connectFeedbackWarned_ = false;
    SetHover({}, {});
    SetHoverNode({});
    SetHoverArrowEnd({});
    InvalidateArrangement();
    return true;
}

Optional<GraphPinRef> GraphCanvas::RelinkTargetAt(Vec2 local) const noexcept {
    GraphHit hit;
    if (!relink_ || nodeLayer_.Get() == nullptr || !HitTestNodes(local, hit)) {
        return {};
    }

    const nodegraph::PinDirection direction =
        relink_->end.head ? nodegraph::PinDirection::Input : nodegraph::PinDirection::Output;
    if (const Optional<GraphPinRef> pin = BorderPin(hit.node, direction)) {
        return pin;
    }

    // 보통 상자에서는 방향이 맞는 핀에만 놓는다.
    return hit.kind == GraphHitKind::Pin && BorderNode(hit.node) == nullptr &&
                   hit.direction == direction
               ? Optional<GraphPinRef>(GraphPinRef{hit.node, hit.pin, hit.direction})
               : Optional<GraphPinRef>();
}

void GraphCanvas::MoveRelink(Vec2 local) noexcept {
    connectCursor_ = local;
    const Optional<GraphPinRef> target = RelinkTargetAt(local);
    if (!(target == relink_->target)) {
        relink_->target = target;
        relink_->allowed = false;
        Array<GraphConnectLine> lines(allocator_);
        if (target) {
            CheckRelinkTarget(*target, lines);
        }

        ShowConnectLines(lines);
    }

    // 미리 보기의 끝과 피드백의 자리는 배치가 정한다.
    InvalidateArrangement();
    InvalidatePaint();
}

void GraphCanvas::CheckRelinkTarget(const GraphPinRef& target,
                                    Array<GraphConnectLine>& lines) noexcept {
    using namespace graph_canvas_relink;
    auto read = model_->Read();
    if (!read) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not read its model to check a connection move ({Error})",
                     ErrorCodeName(read.Error()));
        return;
    }

    const nodegraph::GraphReadView view = read.Value().View();
    const auto check = nodegraph::CheckGraphRelink(
        view, RelinkTo(graph_, relink_->end, relink_->links.View(), relink_->edge, target),
        allocator_);
    if (!check) {
        Log::Warning(LogGraphView, "A graph canvas could not check a connection move ({Error})",
                     ErrorCodeName(check.Error()));
        return;
    }

    Result<void> built = Result<void>::Success();
    switch (check.Value().issue) {
    case nodegraph::GraphRelinkIssue::None:
        relink_->allowed = true;
        built = lines.TryPushBack(
            GraphConnectLine{GraphConnectMessage::Relink, 0, RelinkText(relink_->links.Size())});
        break;
    case nodegraph::GraphRelinkIssue::Denied: {
        const nodegraph::GraphSchema* schema = view.Registry().FindSchema(view.Document().domain);
        built = BuildConnectFeedback({&check.Value().connection, 1}, true, false, schema, lines);
        // 이을 수는 있지만 이 화살표의 종류로는 이을 수 없다.
        if (built && check.Value().connection.Allowed()) {
            lines.Clear();
            built = lines.TryPushBack(
                GraphConnectLine{GraphConnectMessage::RelinkMismatch, 0,
                                 ConnectMessageText(GraphConnectMessage::RelinkMismatch)});
        }

        break;
    }
    case nodegraph::GraphRelinkIssue::BreaksOthers:
        built = lines.TryPushBack(
            GraphConnectLine{GraphConnectMessage::RelinkBreaksOthers, 0,
                             ConnectMessageText(GraphConnectMessage::RelinkBreaksOthers)});
        break;
    case nodegraph::GraphRelinkIssue::SameEnd:
    case nodegraph::GraphRelinkIssue::NotArrow:
        break;
    }

    if (!built) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not build its connection feedback ({Error})",
                     ErrorCodeName(built.Error()));
    }
}

void GraphCanvas::EndRelink(Vec2 local) noexcept {
    using namespace graph_canvas_relink;
    MoveRelink(local);
    if (!relink_->target || !relink_->allowed) {
        // 빈 곳, 처음의 노드, 이을 수 없는 노드다. 바뀌는 것이 없다.
        ResetLeftGesture();
        return;
    }

    // Execute의 통지가 이 몸짓을 멈추지 않게 먼저 끝낸다. 통지가 캔버스의 모델을 바꿀 수도 있다.
    const SharedPtr<GraphViewModel> model = model_;
    nodegraph::GraphCommandList list(allocator_);
    Result<void> built = Result<void>::Success();
    {
        auto read = model->Read();
        built =
            read
                ? nodegraph::AppendGraphRelink(read.Value().View(),
                                               RelinkTo(graph_, relink_->end, relink_->links.View(),
                                                        relink_->edge, *relink_->target),
                                               allocator_, list)
                : Result<void>::Failure(read.Error());
    }

    ResetLeftGesture();
    if (!built) {
        Log::Warning(LogGraphView, "A graph canvas could not build a connection move ({Error})",
                     ErrorCodeName(built.Error()));
        return;
    }

    const GraphEditResult moved =
        model->Execute(list, Text(Loc("GraphView.RelinkConnection", "Relink Connection")));
    if (!moved.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not move a connection ({Error}, issue {Issue})",
                     ErrorCodeName(moved.error), static_cast<uint32>(moved.issue));
    }
}

void GraphCanvas::DiscardRelink() noexcept {
    if (!relink_) {
        return;
    }

    relink_.Reset();
    connectMessages_.Clear();
    connectTexts_.Clear();
    if (arrowLayer_.Get() != nullptr) {
        (void)arrowLayer_->SetPreviews({});
    }

    if (overlayLayer_.Get() != nullptr) {
        (void)overlayLayer_->SetFeedback({});
    }
}

void GraphCanvas::PlaceRelinkPreview() noexcept {
    if (!relink_ || arrowLayer_.Get() == nullptr) {
        return;
    }

    const GraphArrowEnd& end = relink_->end;
    const Optional<Box2<float>> kept = NodeBounds(end.head ? end.from : end.to);
    if (kept) {
        // 놓을 수 있는 노드 위면 그 상자, 아니면 포인터다.
        const Vec2 cursor = view_.PanelToGraph(connectCursor_);
        const Optional<Box2<float>> target = relink_->allowed && relink_->target
                                                 ? NodeBounds(relink_->target->node)
                                                 : Optional<Box2<float>>();
        const Box2<float> other = target ? *target : Box2<float>(cursor, cursor);
        const GraphArrowPath path =
            end.head ? ComputeGraphArrowPath(*kept, other) : ComputeGraphArrowPath(other, *kept);
        if (auto placed = arrowLayer_->SetPreviews({&path, 1}); !placed) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not place its connection preview ({Error})",
                         ErrorCodeName(placed.Error()));
        }
    }

    if (overlayLayer_.Get() != nullptr) {
        overlayLayer_->SetFeedbackAnchor(connectCursor_, !end.head);
    }
}

} // namespace rocks::editor
