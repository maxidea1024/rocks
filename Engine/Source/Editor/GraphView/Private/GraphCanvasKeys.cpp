#include <GraphView/GraphCanvas.h>

#include "GraphGestureRules.h"
#include "GraphNodeLayer.h"
#include "GraphViewLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphActions.h>

// 키로 노드 만들기다(Docs/Design/NodeGraph 11.4.13절 GD-V106 — UE SNodePanel::OnMouseButtonUp과
// SGraphPanel::OnKeyDown): 키를 누른 채 빈 곳을 클릭하거나, 핀 하나에서 선을 끄는 동안 키를 누른다.
namespace rocks::editor {

namespace {

// from과 이어진 새 노드 node의 핀이다(list의 잇기 명령에서 찾는다).
Optional<GraphPinRef> LinkedNewPin(const nodegraph::GraphCommandList& list, Guid node,
                                   const GraphPinRef& from) noexcept {
    for (const nodegraph::GraphCommand& command : list.View()) {
        if (command.kind != nodegraph::GraphCommandKind::Connect) {
            continue;
        }

        const nodegraph::GraphEdge& edge = command.edge;
        if (from.direction == nodegraph::PinDirection::Output && edge.fromNode == from.node &&
            edge.fromPin == from.pin && edge.toNode == node) {
            return GraphPinRef{node, edge.toPin, nodegraph::PinDirection::Input};
        }

        if (from.direction == nodegraph::PinDirection::Input && edge.toNode == from.node &&
            edge.toPin == from.pin && edge.fromNode == node) {
            return GraphPinRef{node, edge.fromPin, nodegraph::PinDirection::Output};
        }
    }

    return {};
}

// 목록이 만드는 첫 노드다(없으면 빈 Guid).
Guid AddedNode(const nodegraph::GraphCommandList& list) noexcept {
    for (const nodegraph::GraphCommand& command : list.View()) {
        if (command.kind == nodegraph::GraphCommandKind::AddNode) {
            return command.nodeData.id;
        }
    }

    return {};
}

bool IsRerouteType(GraphViewModel& model, Name type) noexcept {
    auto read = model.Read();
    return read && read.Value().View().Registry().RerouteType() == type;
}

} // namespace

void GraphCanvas::SetNodeKeySource(NodeKeySource&& source) noexcept {
    nodeKeySource_ = Move(source);
    heldChord_.Reset();
}

void GraphCanvas::TrackNodeKey(const ui::KeyEvent& key) noexcept {
    if (key.input.type == input::InputEventType::KeyDown) {
        if (nodeKeySource_.IsBound() && !IsReadOnly()) {
            heldChord_ = key.chord;
            heldKeyUser_ = key.user;
        }

        return;
    }

    // 다른 키를 뗀 것은 지금 조합과 상관없다.
    if (key.input.type == input::InputEventType::KeyUp && heldChord_ &&
        heldChord_->key == key.input.key) {
        ForgetNodeKey(key.user);
    }
}

void GraphCanvas::ForgetNodeKey(uint32 user) noexcept {
    if (heldKeyUser_ == user) {
        heldChord_.Reset();
    }
}

void GraphCanvas::OnKeyCancelled(uint32 userId, input::Key key) noexcept {
    if (heldChord_ && heldChord_->key == key) {
        ForgetNodeKey(userId);
    }

    Element::OnKeyCancelled(userId, key);
}

void GraphCanvas::OnFocusLost(uint32 userId) noexcept {
    // 다른 창에서 뗀 키는 알 수 없다.
    ForgetNodeKey(userId);
    Element::OnFocusLost(userId);
}

void GraphCanvas::SetOnFocusEntered(Delegate<void()>&& handler) noexcept {
    onFocusEntered_ = Move(handler);
}

void GraphCanvas::OnFocusWithinChanged(uint32 user, bool within) noexcept {
    Element::OnFocusWithinChanged(user, within);
    if (within) {
        onFocusEntered_.ExecuteIfBound();
    }
}

void GraphCanvas::OnFocusHolderEnabledChanged(uint32 user, bool enabled) noexcept {
    if (!enabled) {
        ForgetNodeKey(user);
    }

    Element::OnFocusHolderEnabledChanged(user, enabled);
}

bool GraphCanvas::PlaceNodeByClick(Vec2 local, uint32 user) noexcept {
    if (!nodeKeySource_.IsBound() || !heldChord_ || heldKeyUser_ != user || IsReadOnly()) {
        return false;
    }

    const Optional<nodegraph::GraphActionEntry> entry = nodeKeySource_.Execute(*heldChord_);
    if (!entry) {
        return false;
    }

    // UE처럼 만들고 나면 잊는다(누른 채면 반복 입력이 다시 적는다).
    heldChord_.Reset();
    if (!PlaceAction(*entry, view_.PanelToGraph(local), {}, user)) {
        return false;
    }

    // 만들며 이름 칸이 열렸으면 누르고 있는 키의 글자는 이름이 아니다.
    SetRenameSwallowText(CommentRenameBox() != nullptr || NodeRenameBox() != nullptr);
    return true;
}

bool GraphCanvas::PlaceNodeOnWire(const ui::KeyEvent& key) noexcept {
    if (leftGesture_ != LeftGesture::Connect || connectPins_.Size() != 1 || key.input.repeat ||
        key.user != pressUser_ || !nodeKeySource_.IsBound() || model_.Get() == nullptr ||
        IsReadOnly()) {
        return false;
    }

    const Optional<nodegraph::GraphActionEntry> entry = nodeKeySource_.Execute(key.chord);
    if (!entry || entry->kind != nodegraph::GraphActionKind::NodeType) {
        return false;
    }

    Array<GraphPinRef> pins(allocator_);
    if (auto copied = pins.TryAppend(connectPins_.View()); !copied) {
        Log::Warning(LogGraphView, "A graph canvas could not place a node on its wire ({Error})",
                     ErrorCodeName(copied.Error()));
        return false;
    }

    // 끌기는 여기서 끝난다. 버튼을 뗄 때 capture만 놓는다. 옮기기 bracket은 직접 닫으므로 표지를
    // 먼저 내린다(핀 밖에 놓을 때와 같다 — EndConnect).
    const SharedPtr<GraphViewModel> model = model_;
    const Guid graph = graph_;
    const bool moving = connectMove_;
    const bool stale = connectStale_;
    const Vec2 local = connectCursor_;
    connectMove_ = false;
    ResetLeftGesture();
    leftGesture_ = LeftGesture::Ended;
    heldChord_.Reset();
    if (moving && !CloseConnectMove(model, true)) {
        Log::Info(LogGraphView,
                  "A graph canvas pin link move did not commit; no node is placed on its wire");
        return true;
    }

    if (stale && !KeepLiveConnectPins(model, pins)) {
        return true;
    }

    // 옮기기를 확정하는 동안 통지를 받은 쪽이 모델이나 그래프를 바꿨을 수 있다.
    if (model_.Get() != model.Get() || graph_ != graph || IsReadOnly()) {
        return true;
    }

    const GraphPinRef from = pins[0];
    const Guid made = PlaceActionOnPin(model, *entry, view_.PanelToGraph(local), from);
    const NodeEntry* node = made == Guid{} ? nullptr : nodes_.Find(made);
    // 그동안 capture를 잃었으면(Ended가 아님) 이어 끌 버튼이 없다.
    if (model_.Get() != model.Get() || graph_ != graph || leftGesture_ != LeftGesture::Ended ||
        node == nullptr || node->element.Get() == nullptr ||
        !IsRerouteType(*model, entry->nodeType)) {
        return true;
    }

    // 재경유는 선의 중간이므로 같은 방향의 핀에서 끌기를 이어 간다.
    const GraphNodeContent& content = node->element->Content();
    const Array<GraphNodePinContent>& next =
        from.direction == nodegraph::PinDirection::Output ? content.outputs : content.inputs;
    if (!next.IsEmpty()) {
        const GraphPinRef start[] = {{made, next[0].key, from.direction}};
        // capture는 처음 누른 때부터 쥐고 있다.
        (void)BeginConnect(start, {}, local);
    }

    return true;
}

Guid GraphCanvas::PlaceActionOnPin(const SharedPtr<GraphViewModel>& model,
                                   const nodegraph::GraphActionEntry& entry, Vec2 point,
                                   const GraphPinRef& from) noexcept {
    nodegraph::GraphCommandList list(allocator_);
    if (!BuildPlaceCommands(model, entry, point, Span<const GraphPinRef>(&from, 1), list)) {
        return {};
    }

    Guid made = AddedNode(list);
    const Optional<GraphPinRef> linked = LinkedNewPin(list, made, from);
    if (!linked) {
        // 이을 핀이 없으면 끈 핀과 상관없이 커서 자리에 만든다. 핀을 주고 만든 목록은 입력 핀
        // 왼쪽으로 밀려 있다.
        list.Clear();
        if (!BuildPlaceCommands(model, entry, point, {}, list)) {
            return {};
        }

        made = AddedNode(list);
    }

    // 핀 자리는 노드를 만들어 재야 알 수 있다. 만들기와 옮기기를 한 bracket에 넣어 undo를 하나로
    // 한다.
    GraphEditResult edited =
        model->BeginInteraction(Text(Loc("GraphView.AddNode", "Add Node")), this);
    const bool opened = edited.IsSuccess();
    if (opened) {
        edited = model->UpdateInteraction(this, list);
    }

    if (edited.IsSuccess()) {
        if (linked) {
            MovePinTo(model, *linked, point);
        }

        edited = model->CommitInteraction(this);
    }

    if (!edited.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not place node entry '{Name}' on its wire ({Issue}, "
                     "reason {Reason} at command {Command}, {Error}); the graph is unchanged",
                     entry.displayName, CommandIssueName(edited.issue),
                     StringView(nodegraph::GraphCommandReasonName(edited.failure.reason)),
                     edited.failure.command, ErrorCodeName(edited.error));
        // 실패한 commit이 이미 닫았을 수 있다.
        if (opened && model->InteractionOwner() == this) {
            if (const GraphEditResult cancelled = model->CancelInteraction(this);
                !cancelled.IsSuccess()) {
                Log::Error(LogGraphView, "A graph canvas could not cancel its new node ({Error})",
                           ErrorCodeName(cancelled.error));
            }
        }

        return {};
    }

    if (model_.Get() == model.Get() && made != Guid{}) {
        SetSelection(Span<const Guid>(&made, 1));
    }

    return made;
}

void GraphCanvas::MovePinTo(const SharedPtr<GraphViewModel>& model, const GraphPinRef& pin,
                            Vec2 point) noexcept {
    if (nodeLayer_.Get() == nullptr) {
        return;
    }

    // 배치 전이라 새 노드를 지금 만들고 잰다.
    SyncNodes();
    const float scale = MeasuredLayoutScale();
    if (auto measured = nodeLayer_->Prepass(scale > 0.0f ? scale : 1.0f); !measured) {
        Log::Warning(LogGraphView, "A graph canvas could not measure its new node ({Error})",
                     ErrorCodeName(measured.Error()));
        return;
    }

    const PinSlot slot = FindPinSlot(pin);
    if (slot.node == nullptr) {
        return;
    }

    const GraphNodeLayout& layout = slot.node->Layout();
    const auto& rows =
        pin.direction == nodegraph::PinDirection::Input ? layout.inputs : layout.outputs;
    if (slot.index >= rows.Size()) {
        return;
    }

    const DragNode moved[] = {
        {.node = pin.node, .start = SnapToGraphGrid(point - rows[slot.index].endpoint)}};
    nodegraph::GraphCommandList list(allocator_);
    Result<void> built = Result<void>::Success();
    {
        // 읽기는 명령을 보내기 전에 놓는다(세션 Borrow).
        auto read = model->Read();
        built =
            read ? AppendMoves(read.Value(), moved, {}, list) : Result<void>::Failure(read.Error());
    }

    if (built) {
        const GraphEditResult result = model->UpdateInteraction(this, list);
        built = result.IsSuccess() ? Result<void>::Success() : Result<void>::Failure(result.error);
    }

    if (!built) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not move its new node under the cursor ({Error}); the "
                     "node stays where it was made",
                     ErrorCodeName(built.Error()));
    }
}

} // namespace rocks::editor
