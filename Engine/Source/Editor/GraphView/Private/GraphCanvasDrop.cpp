#include <GraphView/GraphCanvas.h>

#include "GraphActionDragOperation.h"
#include "GraphCanvasActions.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <UiCore/DragEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Text/PlainLabel.h>

// 캔버스에 끌어 놓기다(Docs/Design/NodeGraph 11.4.3절 — UE SGraphPanel::OnDragOver·OnDrop).
// 포인터 아래의 핀을 강조한다. 팔레트의 노드 항목(11.4.13절 GD-V105)은 캔버스가 판정하고 놓으며,
// 다른 끌기는 호스트 처리기가 한다.
namespace rocks::editor {

namespace {

constexpr TextLiteral DropReadOnlyHint = Loc("GraphView.Drop.ReadOnly", "This graph is read-only");
constexpr TextLiteral DropAlreadyPlacedHint =
    Loc("GraphView.Drop.AlreadyPlaced", "Only one {Name} node is allowed");
constexpr TextLiteral DropNoConnectionHint =
    Loc("GraphView.Drop.NoConnection", "{Name} cannot be connected to this pin");
constexpr TextLiteral DropCircularHint =
    Loc("GraphView.Drop.Circular", "{Name} would cause a circular dependency");
constexpr TextLiteral DropUnreadableHint =
    Loc("GraphView.Drop.Unreadable", "{Name} could not be read");

} // namespace

void GraphCanvas::SetDropHandler(GraphDropHandler&& handler) noexcept {
    dropHandler_ = Move(handler);
}

Optional<GraphDropSpot> GraphCanvas::DropSpotAt(const ui::DragEvent& event,
                                                bool takesNodes) const noexcept {
    const Optional<Vec2> local = Local(event.pointer.position);
    if (!local || model_.Get() == nullptr || model_->IsReadOnly()) {
        return {};
    }

    const GraphHit hit = BorderAsNode(HitTestGraph(*local));
    const bool isNode = hit.kind == GraphHitKind::Node || ButtonOfHit(hit.kind);
    if (isNode && !takesNodes) {
        return {};
    }

    GraphDropSpot spot{.graph = graph_, .point = view_.PanelToGraph(*local)};
    if (isNode) {
        spot.node = hit.node;
    } else if (hit.kind == GraphHitKind::Pin) {
        spot.pin = GraphPinRef{hit.node, hit.pin, hit.direction};
    }

    return spot;
}

ui::DragOverReply GraphCanvas::OnActionDragOver(GraphActionDragOperation& drag,
                                                const ui::DragEvent& event) noexcept {
    if (model_.Get() == nullptr) {
        SetHover({}, {});
        return ui::DragOverReply::Unhandled;
    }

    const auto reject = [this, &drag](Optional<Text> hint) noexcept {
        SetHover({}, {});
        drag.ForgetJudgement();
        drag.SetVerdict(ui::DragOverReply::Reject, Move(hint));
        return ui::DragOverReply::Reject;
    };
    if (model_->IsReadOnly()) {
        return reject(Text(DropReadOnlyHint));
    }

    const Optional<GraphDropSpot> spot = DropSpotAt(event);
    if (!spot) {
        return reject({});
    }

    SetHover(spot->pin, {});
    if (const Optional<ui::DragOverReply> judged = drag.Judged(*this, spot->pin)) {
        return *judged;
    }

    const auto block = CheckActionAt(drag.Entry(), *spot);
    const auto named = [&drag](const TextLiteral& text) noexcept {
        return Text::Format(text, {{"Name", ui::BlankIfEmpty(drag.Label())}});
    };
    ui::DragOverReply verdict = ui::DragOverReply::Reject;
    if (!block) {
        if (drag.TakeFailureLog()) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not judge dropping node entry '{Name}' ({Error})",
                         drag.Entry().displayName, ErrorCodeName(block.Error()));
        }

        drag.SetVerdict(verdict, named(DropUnreadableHint));
    } else if (block.Value() == nodegraph::GraphActionBlock::AlreadyPlaced) {
        drag.SetVerdict(verdict, named(DropAlreadyPlacedHint));
    } else if (block.Value() == nodegraph::GraphActionBlock::NoConnection) {
        drag.SetVerdict(verdict, named(DropNoConnectionHint));
    } else if (block.Value() == nodegraph::GraphActionBlock::CircularDependency) {
        drag.SetVerdict(verdict, named(DropCircularHint));
    } else {
        verdict = ui::DragOverReply::Accept;
        drag.SetVerdict(verdict);
    }

    drag.KeepJudgement(*this, spot->pin, verdict);
    return verdict;
}

bool GraphCanvas::OnActionDrop(const GraphActionDragOperation& drag,
                               const ui::DragEvent& event) noexcept {
    const Optional<GraphDropSpot> spot = DropSpotAt(event);
    SetHover({}, {});
    if (!spot) {
        return false;
    }

    // 끄는 사이 문서가 바뀌었을 수 있어 다시 판정한다.
    const nodegraph::GraphActionEntry& entry = drag.Entry();
    const auto block = CheckActionAt(entry, *spot);
    if (!block || block.Value() != nodegraph::GraphActionBlock::None) {
        Log::Info(LogGraphView, "Node entry '{Name}' was not dropped; it is not allowed there",
                  entry.displayName);
        return false;
    }

    const Span<const GraphPinRef> pins =
        spot->pin ? Span<const GraphPinRef>(&*spot->pin, 1) : Span<const GraphPinRef>();
    if (!PlaceAction(entry, spot->point, pins, event.pointer.userId)) {
        return false;
    }

    // 놓은 노드에 바로 키(Delete 등)를 쓸 수 있게 한다. 이름 칸이 열렸으면 그것이 초점을 갖는다.
    ui::Application* app = ui::Application::Find(*this);
    if (app == nullptr || CommentRenameBox() != nullptr || NodeRenameBox() != nullptr) {
        return true;
    }

    if (auto focused = app->SetFocus(event.pointer.userId, *this); !focused) {
        Log::Warning(LogGraphView, "A graph canvas could not take focus after a drop ({Error})",
                     ErrorCodeName(focused.Error()));
    }

    return true;
}

Result<nodegraph::GraphActionBlock>
GraphCanvas::CheckActionAt(const nodegraph::GraphActionEntry& entry,
                           const GraphDropSpot& spot) noexcept {
    using Checked = Result<nodegraph::GraphActionBlock>;
    auto read = model_->Read();
    if (!read) {
        return Checked::Failure(read.Error());
    }

    const nodegraph::GraphReadView view = read.Value().View();
    nodegraph::GraphMenuPin pin;
    if (spot.pin) {
        pin = ToGraphMenuPin(*spot.pin);
    }

    const nodegraph::GraphMenuQuery query{
        .view = &view,
        .layout = &read.Value().Layout(),
        .graph = spot.graph,
        .position = spot.point,
        .fromPins = Span<const nodegraph::GraphMenuPin>(&pin, spot.pin ? 1 : 0),
        .prepareNode = &prepareNode_};
    return nodegraph::CheckGraphAction(query, entry, allocator_);
}

ui::DragOverReply GraphCanvas::OnDragOver(const ui::DragEvent& event) noexcept {
    if (auto* action = ui::DragOperationCast<GraphActionDragOperation>(event.operation.Get())) {
        return OnActionDragOver(*action, event);
    }

    if (!dropHandler_.over.IsBound()) {
        return Element::OnDragOver(event);
    }

    const Optional<GraphDropSpot> spot = DropSpotAt(event, dropHandler_.takesNodes);
    SetHover(spot ? spot->pin : Optional<GraphPinRef>(), {});
    if (!spot) {
        dropHandler_.leave.ExecuteIfBound(event);
        return ui::DragOverReply::Unhandled;
    }

    return dropHandler_.over.Execute(*spot, event);
}

void GraphCanvas::OnDragLeave(const ui::DragEvent& event) noexcept {
    SetHover({}, {});
    if (auto* action = ui::DragOperationCast<GraphActionDragOperation>(event.operation.Get())) {
        action->ForgetJudgement();
        action->SetVerdict(ui::DragOverReply::Unhandled);
        return;
    }

    dropHandler_.leave.ExecuteIfBound(event);
}

bool GraphCanvas::OnDrop(const ui::DragEvent& event) noexcept {
    if (const auto* action =
            ui::DragOperationCast<GraphActionDragOperation>(event.operation.Get())) {
        return OnActionDrop(*action, event);
    }

    if (!dropHandler_.drop.IsBound()) {
        return Element::OnDrop(event);
    }

    const Optional<GraphDropSpot> spot = DropSpotAt(event, dropHandler_.takesNodes);
    SetHover({}, {});
    return spot && dropHandler_.drop.Execute(*spot, event);
}

} // namespace rocks::editor
