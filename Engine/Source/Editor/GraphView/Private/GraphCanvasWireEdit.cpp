#include "GraphOverlayLayer.h"
#include "GraphViewLog.h"
#include "GraphWireLayer.h"

#include <Core/Diagnostics/Log.h>
#include <GraphView/GraphCanvas.h>
#include <Localization/Loc.h>
#include <NodeGraphTools/GraphActions.h>
#include <UiCore/InputMetrics.h>

// 캔버스의 연결선 편집이다(Docs/Design/NodeGraph 11.4.15절 GD-V127·GD-V128 — UE SGraphPanel 두 번
// 누르기의 재경유와 wire slicing).

namespace rocks::editor {

bool GraphCanvas::WiresEditable() const noexcept {
    return model_.Get() != nullptr && !model_->IsReadOnly();
}

void GraphCanvas::InsertRerouteOn(const nodegraph::GraphEdge& edge, Vec2 graphPoint) noexcept {
    const SharedPtr<GraphViewModel> model = model_;
    nodegraph::GraphIdSource* ids = model->Ids();
    if (ids == nullptr) {
        Log::Warning(LogGraphView,
                     "A graph canvas model has no id source; a reroute cannot be inserted");
        return;
    }

    nodegraph::GraphCommandList list(allocator_);
    Guid node;
    {
        auto read = model->Read();
        if (!read) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not read its model to insert a reroute ({Error})",
                         ErrorCodeName(read.Error()));
            return;
        }

        // 점의 가운데가 누른 자리에 온다(격자에 맞추면 선이 꺾인다).
        auto built = nodegraph::BuildInsertRerouteCommands(
            read.Value().View(), graph_, edge, graphPoint - nodeStyle_.rerouteSize * 0.5f, *ids,
            allocator_, list);
        if (!built) {
            if (built.Error() == ErrorCode::Unsupported) {
                Log::Info(LogGraphView,
                          "The ends of the clicked wire cannot connect to a reroute; nothing is "
                          "inserted");
            } else {
                Log::Warning(LogGraphView, "A graph canvas could not insert a reroute ({Error})",
                             ErrorCodeName(built.Error()));
            }

            return;
        }

        node = built.Value();
    }

    const GraphEditResult inserted =
        model->Execute(list, Text(Loc("GraphView.CreateRerouteNode", "Create Reroute Node")));
    if (!inserted.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not insert a reroute ({Error}, issue {Issue})",
                     ErrorCodeName(inserted.error), static_cast<uint32>(inserted.issue));
        return;
    }

    if (model_.Get() == model.Get()) {
        const Guid nodes[] = {node};
        SetSelection(Span<const Guid>(nodes));
    }
}

ui::PointerReply GraphCanvas::BeginSlice(const ui::PointerEvent& event,
                                         const Optional<GraphHit>& wire, Vec2 local) noexcept {
    RecordPress(event);
    leftGesture_ = LeftGesture::Slice;
    pressWire_ = wire;
    sliceStart_ = view_.PanelToGraph(local);
    sliceEnd_ = sliceStart_;
    return {.handled = true, .capture = true};
}

Optional<GraphSliceLine> GraphCanvas::SliceLine() const noexcept {
    if (leftGesture_ != LeftGesture::Slice || leftTravel_ <= ui::PointerDragThreshold ||
        !AltDown(pressUser_)) {
        return {};
    }

    return GraphSliceLine{view_.GraphToPanel(sliceStart_), view_.GraphToPanel(sliceEnd_)};
}

usize GraphCanvas::SlicedWireCount() const noexcept {
    if (wireLayer_.Get() == nullptr) {
        return 0;
    }

    usize count = 0;
    const GraphWireLayer& wires = *wireLayer_;
    for (usize index = 0; index < wires.VisibleWireCount(); ++index) {
        count += wires.VisibleWireAt(index).sliced ? 1 : 0;
    }

    return count;
}

Result<void> GraphCanvas::CollectSlicedWires(const GraphSliceLine& line,
                                             Array<nodegraph::GraphEdge>& out) const noexcept {
    if (wireLayer_.Get() == nullptr) {
        return Result<void>::Success();
    }

    Array<Vec2> points(allocator_);
    const GraphWireLayer& wires = *wireLayer_;
    for (usize index = 0; index < wires.VisibleWireCount(); ++index) {
        const GraphWireEntry& wire = wires.VisibleWireAt(index);
        auto crossed = SliceCrossesWire(line,
                                        ComputeWirePath(wire.start, wire.end, wires.WireForm(),
                                                        wire.startDirection, wire.endDirection),
                                        points);
        if (!crossed) {
            return Result<void>::Failure(crossed.Error());
        }

        if (!crossed.Value()) {
            continue;
        }

        if (auto pushed = out.TryPushBack(wire.edge); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void GraphCanvas::PlaceSlice() noexcept {
    const Optional<GraphSliceLine> line = SliceLine();
    if (overlayLayer_.Get() != nullptr) {
        overlayLayer_->SetSlice(line);
    }

    // 지난 표지는 ShowWires가 지웠다.
    if (!line) {
        return;
    }

    Array<nodegraph::GraphEdge> edges(allocator_);
    if (auto collected = CollectSlicedWires(*line, edges); !collected) {
        Log::Warning(LogGraphView, "A graph canvas could not find the wires it slices ({Error})",
                     ErrorCodeName(collected.Error()));
        return;
    }

    for (const nodegraph::GraphEdge& edge : edges) {
        wireLayer_->FindWire(edge)->sliced = true;
    }
}

void GraphCanvas::EndSlice(const ui::PointerEvent& event) noexcept {
    const Optional<Vec2> local = Local(event.position);
    const bool click = leftTravel_ <= ui::PointerDragThreshold;
    const Optional<GraphHit> pressed = pressWire_;
    Array<nodegraph::GraphEdge> edges(allocator_);
    if (local && AltDown(event.userId) && WiresEditable()) {
        sliceEnd_ = view_.PanelToGraph(*local);
        Result<void> collected = Result<void>::Success();
        if (const Optional<GraphSliceLine> line = SliceLine()) {
            collected = CollectSlicedWires(*line, edges);
        } else if (click && pressed) {
            collected = edges.TryPushBack(pressed->edge);
        }

        if (!collected) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not find the wires it slices ({Error})",
                         ErrorCodeName(collected.Error()));
            edges.Clear();
        }
    }

    ResetLeftGesture();
    if (click && !pressed) {
        // 빈 곳의 Alt 클릭은 여느 빈 곳 클릭이다.
        ClearSelection();
        if (local) {
            (void)PlaceNodeByClick(*local, event.userId);
        }

        return;
    }

    BreakEdges(edges.View(), edges.Size() == 1
                                 ? Text(Loc("GraphView.BreakPinLink", "Break Pin Link"))
                                 : Text(Loc("GraphView.SliceConnections", "Slice Connections")));
}

} // namespace rocks::editor
