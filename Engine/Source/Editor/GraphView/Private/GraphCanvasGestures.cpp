#include "GraphCommentLayer.h"
#include "GraphCommentRules.h"
#include "GraphGestureRules.h"
#include "GraphLayoutLookup.h"
#include "GraphNodeLayer.h"
#include "GraphOverlayLayer.h"
#include "GraphViewLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphFit.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphClone.h>
#include <UiCore/InputMetrics.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Application.h>

// 캔버스의 선택·왼쪽 버튼 몸짓·키다(Docs/Design/NodeGraph 11.4절 NG5c — GraphCanvas.cpp에서 나눈
// 함수들).

namespace rocks::editor {

namespace {

GraphEditResult GestureFailure(ErrorCode error) noexcept {
    GraphEditResult result;
    result.status = CommandStatus::Failed;
    result.error = error;
    return result;
}

float GestureLength(Vec2 value) noexcept {
    return math::Sqrt(value.x * value.x + value.y * value.y);
}

Text MoveNodesTitle(usize count) noexcept {
    return count == 1 ? Text(Loc("GraphView.MoveNode", "Move Node"))
                      : Text(Loc("GraphView.MoveNodes", "Move Nodes"));
}

Text DeleteNodesTitle(usize count) noexcept {
    return count == 1 ? Text(Loc("GraphView.DeleteNode", "Delete Node"))
                      : Text(Loc("GraphView.DeleteNodes", "Delete Nodes"));
}

Text MoveCommentsTitle(usize count) noexcept {
    return count == 1 ? Text(Loc("GraphView.MoveComment", "Move Comment"))
                      : Text(Loc("GraphView.MoveComments", "Move Comments"));
}

Text DeleteCommentsTitle(usize count) noexcept {
    return count == 1 ? Text(Loc("GraphView.DeleteComment", "Delete Comment"))
                      : Text(Loc("GraphView.DeleteComments", "Delete Comments"));
}

// ids 가운데 present에 있는 것만 out에 담는다(순서 그대로). 오류: 할당 실패.
Result<void> KeepPresent(Span<const Guid> ids, const OrderedSet<Guid>& present,
                         OrderedSet<Guid>& out) noexcept {
    for (const Guid& id : ids) {
        if (!present.Contains(id)) {
            continue;
        }

        if (auto added = out.Add(Guid(id)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace

void GraphCanvas::SetSelection(Span<const Guid> nodes) noexcept {
    SetSelection(nodes, {});
}

void GraphCanvas::SetSelection(Span<const Guid> nodes, Span<const Guid> comments) noexcept {
    // 지금 그래프 문서로 거른다(첫 배치 전에도 고를 수 있게 — 화면 노드는 배치에서 생긴다).
    OrderedSet<Guid> present(allocator_);
    OrderedSet<Guid> presentComments(allocator_);
    if (model_.Get() != nullptr && !(graph_ == Guid{})) {
        auto read = model_->Read();
        if (!read) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not read its model to select nodes ({Error})",
                         ErrorCodeName(read.Error()));
            return;
        }

        for (const nodegraph::Graph& graph : read.Value().Document().graphs) {
            if (!(graph.id == graph_)) {
                continue;
            }

            for (const nodegraph::GraphNode& node : graph.nodes) {
                if (auto added = present.Add(Guid(node.id)); !added) {
                    Log::Warning(LogGraphView,
                                 "A graph canvas could not change its selection ({Error})",
                                 ErrorCodeName(added.Error()));
                    return;
                }
            }

            break;
        }

        for (const nodegraph::GraphLayout& layout : read.Value().Layout().graphs) {
            // 고를 주석이 없으면 모으지 않는다.
            if (comments.IsEmpty() || !(layout.graph == graph_)) {
                continue;
            }

            for (const nodegraph::CommentBox& comment : layout.comments) {
                if (auto added = presentComments.Add(Guid(comment.id)); !added) {
                    Log::Warning(LogGraphView,
                                 "A graph canvas could not change its selection ({Error})",
                                 ErrorCodeName(added.Error()));
                    return;
                }
            }

            break;
        }
    }

    OrderedSet<Guid> next(allocator_);
    OrderedSet<Guid> nextComments(allocator_);
    Result<void> kept = KeepPresent(nodes, present, next);
    if (kept) {
        kept = KeepPresent(comments, presentComments, nextComments);
    }

    if (!kept) {
        Log::Warning(LogGraphView, "A graph canvas could not change its selection ({Error})",
                     ErrorCodeName(kept.Error()));
        return;
    }

    CommitSelection(Move(next), Move(nextComments));
}

void GraphCanvas::SelectNodesKeepingComments(Span<const Guid> nodes) noexcept {
    Array<Guid> comments(allocator_);
    for (const Guid& comment : commentSelection_) {
        if (auto pushed = comments.TryPushBack(Guid(comment)); !pushed) {
            Log::Warning(LogGraphView, "A graph canvas could not change its selection ({Error})",
                         ErrorCodeName(pushed.Error()));
            return;
        }
    }

    SetSelection(nodes, comments.View());
}

void GraphCanvas::ClearSelection() noexcept {
    CommitSelection(OrderedSet<Guid>(allocator_), OrderedSet<Guid>(allocator_));
}

void GraphCanvas::SelectAll() noexcept {
    OrderedSet<Guid> next(allocator_);
    OrderedSet<Guid> nextComments(allocator_);
    // 노드 층 자식 순서가 그래프 노드 순서다.
    const usize count = nodeLayer_.Get() != nullptr ? nodeLayer_->NodeCount() : 0;
    for (usize index = 0; index < count; ++index) {
        const GraphNodeElement* node = nodeLayer_->NodeAt(index);
        if (node == nullptr) {
            continue;
        }

        if (auto added = next.Add(Guid(node->Content().node)); !added) {
            Log::Warning(LogGraphView, "A graph canvas could not select all nodes ({Error})",
                         ErrorCodeName(added.Error()));
            return;
        }
    }

    for (usize index = 0; index < CommentElementCount(); ++index) {
        if (auto added = nextComments.Add(commentLayer_->CommentAt(index)->CommentId()); !added) {
            Log::Warning(LogGraphView, "A graph canvas could not select all comments ({Error})",
                         ErrorCodeName(added.Error()));
            return;
        }
    }

    CommitSelection(Move(next), Move(nextComments));
}

void GraphCanvas::CommitSelection(OrderedSet<Guid>&& next,
                                  OrderedSet<Guid>&& nextComments) noexcept {
    const bool changed =
        !SameSelection(next, selection_) || !SameSelection(nextComments, commentSelection_);
    selection_ = Move(next);
    commentSelection_ = Move(nextComments);
    ApplySelectionLook();
    if (changed) {
        CancelNodeRenameTimer();
        onSelectionChanged_.ExecuteIfBound();
    }
}

void GraphCanvas::PruneSelection() noexcept {
    const auto missing = [this](const Guid& node) noexcept { return !nodes_.Contains(node); };
    const auto missingComment = [this](const Guid& comment) noexcept {
        return commentLayer_.Get() == nullptr || commentLayer_->Find(comment) == nullptr;
    };
    if (previewActive_) {
        (void)preview_.EraseIf(missing);
        (void)commentPreview_.EraseIf(missingComment);
    }

    if (selection_.IsEmpty() && commentSelection_.IsEmpty()) {
        return;
    }

    usize removed = 0;
    for (const bool comments : {false, true}) {
        auto erased =
            comments ? commentSelection_.EraseIf(missingComment) : selection_.EraseIf(missing);
        if (!erased) {
            Log::Warning(LogGraphView, "A graph canvas could not prune its selection ({Error})",
                         ErrorCodeName(erased.Error()));
            continue;
        }

        removed += erased.Value();
    }

    if (removed > 0) {
        onSelectionChanged_.ExecuteIfBound();
    }
}

bool GraphCanvas::ShownSelected(Guid node) const noexcept {
    return previewActive_ ? preview_.Contains(node) : selection_.Contains(node);
}

void GraphCanvas::ApplySelectionLook() noexcept {
    const auto apply = [this](const Guid& id, NodeEntry& entry) noexcept {
        if (entry.element.Get() != nullptr) {
            entry.element->SetSelected(ShownSelected(id));
        }
    };
    const auto applyTo = [&](const Guid& id) noexcept {
        if (NodeEntry* entry = nodes_.Find(id)) {
            apply(id, *entry);
        }
    };

    // 켜 둔 노드와 이제 켤 노드만 본다(11.4.16절 GD-V139).
    const OrderedSet<Guid>& shown = previewActive_ ? preview_ : selection_;
    if (shownSelectionLost_) {
        nodes_.ForEach(apply);
    } else {
        for (const Guid& id : shownSelection_) {
            applyTo(id);
        }

        for (const Guid& id : shown) {
            applyTo(id);
        }
    }

    shownSelection_.Clear();
    shownSelectionLost_ = !shownSelection_.TryReserve(shown.Count());
    if (!shownSelectionLost_) {
        for (const Guid& id : shown) {
            (void)shownSelection_.TryPushBack(id);
        }
    }

    ApplyCommentSelectionLook();
    MarkArrowLooksStale();

    // 노드 층이 그리기 순서(선택 노드 나중)를 다시 정한다.
    InvalidateArrangement();
    InvalidatePaint();
}

void GraphCanvas::SetOnSelectionChanged(SelectionChangedHandler&& handler) noexcept {
    onSelectionChanged_ = Move(handler);
}

void GraphCanvas::SetOnNodeDoubleClicked(NodeDoubleClickedHandler&& handler) noexcept {
    onNodeDoubleClicked_ = Move(handler);
}

Optional<Box2<float>> GraphCanvas::MarqueeBox() const noexcept {
    if (leftGesture_ != LeftGesture::Marquee || leftTravel_ <= ui::PointerDragThreshold) {
        return {};
    }

    return Box2<float>(
        {math::Min(marqueeStart_.x, marqueeEnd_.x), math::Min(marqueeStart_.y, marqueeEnd_.y)},
        {math::Max(marqueeStart_.x, marqueeEnd_.x), math::Max(marqueeStart_.y, marqueeEnd_.y)});
}

const GraphNodeElement* GraphCanvas::PaintedNodeAt(usize index) const noexcept {
    return nodeLayer_.Get() != nullptr ? nodeLayer_->NodeInPaintOrder(index) : nullptr;
}

usize GraphCanvas::VisibleNodeCount() const noexcept {
    return nodeLayer_.Get() != nullptr ? nodeLayer_->VisibleNodes().Size() : 0;
}

const GraphNodeElement* GraphCanvas::VisibleNodeAt(usize index) const noexcept {
    return index < VisibleNodeCount()
               ? static_cast<const GraphNodeElement*>(nodeLayer_->VisibleNodes()[index].Get())
               : nullptr;
}

Result<void> GraphCanvas::CollectNodePlaces(const GraphViewRead& read,
                                            const OrderedSet<Guid>& nodes,
                                            Array<DragNode>& out) noexcept {
    HashMap<Guid, const nodegraph::NodeLayout*> layouts(allocator_);
    if (auto built = BuildNodeLayoutLookup(read.Layout(), graph_, layouts); !built) {
        return built;
    }

    if (auto reserved = out.TryReserve(nodes.Count()); !reserved) {
        return reserved;
    }

    for (const Guid& node : nodes) {
        // 연결 노드의 자리는 캔버스가 계산한다. 적힌 자리를 옮기면 아무것도 안 보이는 편집이
        // 남는다.
        if (IsLinkNode(node)) {
            continue;
        }

        Vec2 start;
        if (const nodegraph::NodeLayout* const* layout = layouts.Find(node)) {
            start = (*layout)->position;
        } else if (const NodeEntry* entry = nodes_.Find(node);
                   entry != nullptr && entry->element.Get() != nullptr) {
            start = entry->element->GraphPosition();
        } else {
            continue;
        }

        if (auto pushed = out.TryPushBack(DragNode{node, start}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphCanvas::AppendMoves(const GraphViewRead& read, Span<const DragNode> nodes,
                                      Vec2 delta, nodegraph::GraphCommandList& list) noexcept {
    HashMap<Guid, const nodegraph::NodeLayout*> layouts(allocator_);
    if (auto built = BuildNodeLayoutLookup(read.Layout(), graph_, layouts); !built) {
        return built;
    }

    for (const DragNode& moved : nodes) {
        // 지금 배치를 복사해 위치만 바꾼다(고급 펼침·말풍선 등 나머지 필드는 그대로 — 공용 복제가
        // 필드를 빠뜨리지 않는다).
        nodegraph::NodeLayout next(allocator_);
        if (const nodegraph::NodeLayout* const* found = layouts.Find(moved.node)) {
            if (auto copied = nodegraph::CloneNodeLayout(**found, next); !copied) {
                return copied;
            }
        }

        next.node = moved.node;
        next.position = moved.start + delta;
        if (auto added = list.SetLayout(graph_, moved.node, next); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphCanvas::CollectDeletableSelection(Array<Guid>& out) const noexcept {
    auto read = model_->Read();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const nodegraph::GraphDocument& document = read.Value().Document();
    const nodegraph::NodeTypeRegistry& registry = read.Value().Registry();
    const nodegraph::Graph* graph = read.Value().View().FindGraph(graph_);
    if (graph == nullptr) {
        return Result<void>::Success();
    }

    // 그래프 순서로 모은다(결정적). 등록 종류는 CanDelete를 보고, 자리 노드는 지운다(mutator
    // 규칙과 같다).
    for (const nodegraph::GraphNode& node : graph->nodes) {
        if (!selection_.Contains(node.id)) {
            continue;
        }

        const nodegraph::RegisteredNodeType* type =
            registry.FindNodeType(document.domain, node.type);
        if (type != nullptr && !nodegraph::HasCapability(type->descriptor.capabilities,
                                                         nodegraph::NodeCapabilities::CanDelete)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(Guid(node.id)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

GraphEditResult GraphCanvas::DeleteSelection() noexcept {
    if (model_.Get() == nullptr) {
        return GestureFailure(ErrorCode::NotReady);
    }

    if (selection_.IsEmpty() && commentSelection_.IsEmpty()) {
        return {};
    }

    Array<Guid> doomed(allocator_);
    if (auto collected = CollectDeletableSelection(doomed); !collected) {
        return GestureFailure(collected.Error());
    }

    Array<Guid> comments(allocator_);
    if (auto collected = CollectSelectedComments(comments); !collected) {
        return GestureFailure(collected.Error());
    }

    if (doomed.IsEmpty() && comments.IsEmpty()) {
        return {};
    }

    // 읽기 전용이면 묻지 않는다. 아래의 실행을 모델이 거부한다.
    if (!IsReadOnly() && AsksBeforeDelete(DeleteKind::Selection, doomed.View())) {
        return {};
    }

    nodegraph::GraphCommandList list(allocator_);
    if (!doomed.IsEmpty()) {
        if (auto added = list.RemoveNodes(graph_, doomed.View()); !added) {
            return GestureFailure(added.Error());
        }
    }

    // 주석 안의 노드는 남는다(고른 것만 지운다 — GD-V97).
    if (auto added = AppendCommentRemovals(comments.View(), list); !added) {
        return GestureFailure(added.Error());
    }

    return model_->Execute(list, doomed.IsEmpty() ? DeleteCommentsTitle(comments.Size())
                                                  : DeleteNodesTitle(doomed.Size()));
}

void GraphCanvas::DeletePressedNode(Guid node) noexcept {
    if (IsReadOnly()) {
        return;
    }

    const Guid doomed[] = {node};
    if (AsksBeforeDelete(DeleteKind::Pressed, doomed, node)) {
        return;
    }

    nodegraph::GraphCommandList list(allocator_);
    GraphEditResult deleted;
    if (auto added = list.RemoveNodes(graph_, Span<const Guid>(doomed)); !added) {
        deleted = GestureFailure(added.Error());
    } else {
        // Execute가 캔버스 모델을 바꿀 수 있어 지역으로 쥔다.
        const SharedPtr<GraphViewModel> model = model_;
        deleted = model->Execute(list, DeleteNodesTitle(1));
    }

    if (!deleted.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not delete the pressed node ({Error}, issue {Issue})",
                     ErrorCodeName(deleted.error), static_cast<uint32>(deleted.issue));
    }
}

bool GraphCanvas::FitSelection() noexcept {
    if (selection_.IsEmpty() && commentSelection_.IsEmpty()) {
        return FitAll();
    }

    const Optional<GraphViewTransform> fitted = ComputeSelectionFit(GetGeometry().size);
    if (!fitted) {
        return false;
    }

    SetView(*fitted);
    return true;
}

Optional<GraphViewTransform> GraphCanvas::ComputeSelectionFit(Vec2 size) noexcept {
    Array<Box2<float>> boxes(allocator_);
    if (auto collected = CollectSelectionBoxes(boxes); !collected) {
        Log::Warning(LogGraphView, "A graph canvas could not collect its selection ({Error})",
                     ErrorCodeName(collected.Error()));
        return {};
    }

    return FitGraphBox(boxes.View(), size);
}

bool GraphCanvas::ShowNodes(Guid graph, Span<const Guid> nodes) noexcept {
    if (nodes.IsEmpty()) {
        return false;
    }

    if (auto shown = SetGraph(graph); !shown) {
        Log::Warning(LogGraphView, "A graph canvas could not show graph {Graph} ({Error})", graph,
                     ErrorCodeName(shown.Error()));
        return false;
    }

    if (nodes.Size() == 1) {
        return JumpToNode(nodes[0]);
    }

    SetSelection(nodes);
    if (FitSelection()) {
        return true;
    }

    // 다른 그래프로 옮긴 직후라 아직 측정하지 않았다.
    fitPending_ = false;
    jumpPending_.Reset();
    fitSelectionPending_ = true;
    InvalidateArrangement();
    return true;
}

GraphEditResult GraphCanvas::NudgeSelection(Vec2 graphDelta) noexcept {
    if (model_.Get() == nullptr) {
        return GestureFailure(ErrorCode::NotReady);
    }

    if (selection_.IsEmpty() && commentSelection_.IsEmpty()) {
        return {};
    }

    // 주석은 끌 때처럼 안에 든 것과 함께 옮긴다(GD-V93).
    Array<DragNode> places(allocator_);
    Array<DragNode> comments(allocator_);
    if (auto collected = CollectMovedPlaces(true, places, comments); !collected) {
        return GestureFailure(collected.Error());
    }

    // 연결 노드만 골랐다.
    if (places.IsEmpty() && comments.IsEmpty()) {
        return {};
    }

    nodegraph::GraphCommandList list(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            return GestureFailure(read.Error());
        }

        if (auto appended = AppendMoves(read.Value(), places.View(), graphDelta, list); !appended) {
            return GestureFailure(appended.Error());
        }

        if (auto appended = AppendCommentMoves(read.Value(), comments.View(), graphDelta, list);
            !appended) {
            return GestureFailure(appended.Error());
        }
    }

    return model_->Execute(list, PlacedSelectionCount() == 0
                                     ? Text(Loc("GraphView.NudgeComment", "Nudge Comment"))
                                     : Text(Loc("GraphView.NudgeNode", "Nudge Node")));
}

bool GraphCanvas::CancelInteraction() noexcept {
    if (leftGesture_ == LeftGesture::None || leftGesture_ == LeftGesture::Ended) {
        return false;
    }

    if (DragBracketOpen()) {
        FinishNodeDrag(false);
    }

    ResetLeftGesture();
    // capture는 버튼을 뗄 때 놓는다.
    leftGesture_ = LeftGesture::Ended;
    return true;
}

void GraphCanvas::FinishNodeDrag(bool commit) noexcept {
    if (model_.Get() == nullptr || model_->InteractionOwner() != this) {
        // 밖에서(셸·다른 편집) bracket이 닫혔거나 모델이 닫혔다 — 끈 결과는 이미 없다.
        Log::Warning(LogGraphView,
                     "A graph canvas drag lost its interaction before it ended; the drag is "
                     "dropped");
        return;
    }

    if (commit) {
        const GraphEditResult committed = model_->CommitInteraction(this);
        if (committed.IsSuccess()) {
            return;
        }

        Log::Warning(LogGraphView,
                     "A graph canvas could not commit its drag ({Error}, issue {Issue}); "
                     "cancelling it",
                     ErrorCodeName(committed.error), static_cast<uint32>(committed.issue));
        // 실패한 commit이 bracket을 열어 두면 되돌린다(열린 채 두면 모델이 계속 Busy다).
        if (model_->InteractionOwner() != this) {
            return;
        }
    }

    const GraphEditResult cancelled = model_->CancelInteraction(this);
    if (!cancelled.IsSuccess()) {
        Log::Error(LogGraphView,
                   "A graph canvas could not cancel its drag ({Error}, issue {Issue})",
                   ErrorCodeName(cancelled.error), static_cast<uint32>(cancelled.issue));
    }
}

void GraphCanvas::ResetLeftGesture() noexcept {
    // 화살표 줄 누름의 바탕을 지운다(놓기는 끝낸 뒤 hover 바탕을 다시 건다).
    if (leftGesture_ == LeftGesture::ButtonPress) {
        ClearButtonLook();
    }

    leftGesture_ = LeftGesture::None;
    pressWire_.Reset();
    dragNodes_.Clear();
    dragComments_.Clear();
    dragDelta_ = Vec2{};
    dragWarned_ = false;
    // 연결 drag의 미리보기·흐림·피드백을 지운다(옮기기 bracket이 아직 열려 있으면 되돌린다 —
    // NG5d2 GD-V42).
    DiscardConnect();
    DiscardRelink();
    // 끄는 동안 띄우지 않은 노드 툴팁을 다시 기다린다.
    RestartNodeToolTip();
    if (previewActive_) {
        previewActive_ = false;
        preview_.Clear();
        commentPreview_.Clear();
        ApplySelectionLook();
    }

    // 덧층의 marquee와 자르기 선을 지운다.
    InvalidateArrangement();
    InvalidatePaint();
}

Optional<ui::PointerReply> GraphCanvas::HandleLeftPointer(const ui::PointerEvent& event,
                                                          Vec2 local) noexcept {
    switch (event.type) {
    case ui::PointerEventType::Down:
        if (panning_) {
            // pan 중의 다른 버튼은 확대다(GD-V130). 눌렀으면 놓을 때 문맥 메뉴가 뜨지 않는다.
            panZoomTravel_ = 0.0f;
            panTravel_ = math::Max(panTravel_, ui::PointerDragThreshold * 2.0f);
            return ui::PointerReply{.handled = true};
        }

        if (event.button != input::MouseButton::Left) {
            if (leftGesture_ == LeftGesture::None) {
                // 마우스 엄지 단추는 지나온 길이다(11.4.20절 GD-V157 — UE SGraphEditorImpl).
                if ((event.button == input::MouseButton::X1 ||
                     event.button == input::MouseButton::X2) &&
                    TakesNavigation()) {
                    (void)Navigate(event.button == input::MouseButton::X1
                                       ? GraphNavigation::Back
                                       : GraphNavigation::Forward);
                    return ui::PointerReply{.handled = true};
                }

                return {};
            }

            // 고르거나 옮기는 중의 오른쪽 버튼은 하던 일을 정하고 확대로 넘어간다. 그 밖의 버튼과
            // 몸짓은 무시한다.
            if (event.button == input::MouseButton::Right && IsPressPointer(event) &&
                YieldLeftGesture()) {
                ui::PointerReply reply = BeginPan(event, local);
                panTravel_ = ui::PointerDragThreshold * 2.0f;
                return reply;
            }

            return ui::PointerReply{.handled = true};
        }

        if (leftGesture_ != LeftGesture::None) {
            return ui::PointerReply{.handled = true};
        }

        return BeginLeftGesture(event, local);
    case ui::PointerEventType::Move:
        // 누른 포인터의 이동만 몸짓이다(다른 사용자·손가락은 보지 않는다).
        if (leftGesture_ == LeftGesture::None || !IsPressPointer(event)) {
            return {};
        }

        return MoveLeftGesture(event, local);
    case ui::PointerEventType::Up:
        if (event.button != input::MouseButton::Left || leftGesture_ == LeftGesture::None ||
            !IsPressPointer(event)) {
            return {};
        }

        return EndLeftGesture(event);
    default:
        return {};
    }
}

ui::PointerReply GraphCanvas::BeginLeftGesture(const ui::PointerEvent& event, Vec2 local) noexcept {
    // 고치던 이름을 먼저 넣는다. 초점은 이 누름 뒤에 옮겨지므로, 누르자마자 bracket을 여는 연결선
    // 옮기기가 이름을 막지 않게 한다.
    CloseRename(true, false);
    if (const Optional<Guid> mark = NodeMarkAt(local)) {
        return PressNodeMark(event, *mark);
    }

    GraphHit hit = HitTestGraph(local);
    if (const Optional<GraphNodeButton> button = ButtonOfHit(hit.kind)) {
        // 단추 누름은 선택을 그대로 둔다(11.4.11절 ME0c). 누를 수 없으면 노드 누름이다.
        if (ButtonUsable(*button)) {
            RecordPress(event);
            leftGesture_ = LeftGesture::ButtonPress;
            pressNode_ = hit.node;
            pressButton_ = *button;
            SetButtonLook(hit.node, *button, GraphAdvancedArrowState::Pressed);
            return {.handled = true, .capture = true};
        }

        hit.kind = GraphHitKind::Node;
    }

    if (hit.kind == GraphHitKind::Pin && RerouteDot(hit.node) != nullptr) {
        // 재경유 점은 Alt로 지우고, Ctrl은 노드 누름이다(11.4.15절 GD-V125).
        if (AltDown(event.userId)) {
            DeletePressedNode(hit.node);
            return {.handled = true};
        }

        if (ControlDown(event.userId)) {
            hit.kind = GraphHitKind::Node;
        }
    }

    if (hit.kind == GraphHitKind::ArrowEnd) {
        if (PressArrowEnd(event, hit.arrow, local)) {
            return {.handled = true, .capture = true};
        }

        hit = HitTestItems(local);
    }

    if (PressBorder(event, hit)) {
        return {.handled = true, .capture = true};
    }

    if (hit.kind == GraphHitKind::Node && event.clickCount == GraphDoubleClickCount &&
        onNodeDoubleClicked_.IsBound()) {
        onNodeDoubleClicked_.Execute(hit.node);
        return {.handled = true};
    }

    // 주석 제목을 두 번 누르면 이름을 고친다(GD-V95). 고칠 수 없으면 여느 누름이다.
    if (hit.kind == GraphHitKind::Comment && hit.zone == GraphCommentZone::Title &&
        event.clickCount == GraphDoubleClickCount && EditIdle()) {
        (void)RenameComment(hit.comment, event.userId);
        return {.handled = true};
    }

    if (hit.kind == GraphHitKind::Pin) {
        // 핀 누름은 수식키로 연결 drag·끊기·옮기기·복사다(NG5d2 GD-V38 — dead zone 없음).
        return PressPin(event, GraphPinRef{hit.node, hit.pin, hit.direction}, local);
    }

    if (hit.kind == GraphHitKind::Wire && event.clickCount == GraphDoubleClickCount &&
        !ControlDown(event.userId) && !ShiftDown(event.userId) && !AltDown(event.userId) &&
        EditIdle()) {
        // 연결선을 두 번 누르면 재경유를 넣는다(11.4.15절 GD-V127).
        InsertRerouteOn(hit.edge, view_.PanelToGraph(local));
        return {.handled = true};
    }

    // 빈 곳을 두 번 누르면 부모 그래프로 간다(11.4.20절 GD-V157 — UE
    // NavigateToParentGraphByDoubleClick).
    if (hit.kind == GraphHitKind::None && event.clickCount == GraphDoubleClickCount &&
        !ControlDown(event.userId) && !ShiftDown(event.userId) && !AltDown(event.userId) &&
        Navigate(GraphNavigation::Parent)) {
        return {.handled = true};
    }

    if (hit.kind == GraphHitKind::None && AltDown(event.userId) && WiresEditable()) {
        // 빈 곳의 Alt는 자르기 선이다(11.4.15절 GD-V128).
        return BeginSlice(event, {}, local);
    }

    if (hit.kind == GraphHitKind::Wire) {
        // Alt·Ctrl 연결선 누름은 자르기·옮기기다(GD-V39). 그 밖은 아래 marquee다.
        if (Optional<ui::PointerReply> reply = PressWire(event, hit, local)) {
            return *reply;
        }
    }

    if (hit.kind == GraphHitKind::Comment && (ControlDown(event.userId) || AltDown(event.userId))) {
        // 주석 아래 연결선을 먼저 본다(GD-V91 — 큰 주석 안에서도 연결선을 끊고 옮길 수 있다).
        GraphHit wire;
        if (HitTestWires(local, wire)) {
            if (Optional<ui::PointerReply> reply = PressWire(event, wire, local)) {
                return *reply;
            }
        }
    }

    // marquee 종류는 누를 때의 수식키다(UE OperationTypeFromMouseEvent — 클릭·drag 시작은 그
    // 사건의 수식키).
    pressControl_ = ControlDown(event.userId);
    pressShift_ = ShiftDown(event.userId);
    pressAlt_ = AltDown(event.userId);
    RecordPress(event);
    const Vec2 graphPoint = view_.PanelToGraph(local);
    const GraphNodeElement* pressed =
        hit.kind == GraphHitKind::Node ? FindNodeElement(hit.node) : nullptr;
    if (pressed != nullptr) {
        // 혼자 고른 노드의 이름을 다시 누르면 조금 뒤 고친다(11.4.21절 GD-V162).
        if (PressesNodeName(event, hit.node, graphPoint)) {
            StartNodeRenameTimer(hit.node, event.userId);
        }

        leftGesture_ = LeftGesture::NodePress;
        pressNode_ = hit.node;
        pressIsComment_ = false;
        grabOffset_ = graphPoint - pressed->GraphPosition();
    } else if (const Optional<Box2<float>> comment = CommentBounds(hit.comment);
               comment && hit.kind == GraphHitKind::Comment &&
               hit.zone == GraphCommentZone::Title) {
        // 제목 띠는 노드 몸통처럼 고르고 끈다.
        leftGesture_ = LeftGesture::NodePress;
        pressNode_ = hit.comment;
        pressIsComment_ = true;
        grabOffset_ = graphPoint - comment->min;
    } else if (comment && hit.kind == GraphHitKind::Comment && IsGraphCommentEdge(hit.zone) &&
               !IsReadOnly()) {
        // 가장자리는 크기를 바꾼다(GD-V94). 움직이지 않고 떼면 제목처럼 고른다. 고칠 수 없으면
        // 몸통처럼 marquee다.
        leftGesture_ = LeftGesture::CommentEdgePress;
        pressNode_ = hit.comment;
        pressIsComment_ = true;
        grabOffset_ = graphPoint;
        resizeZone_ = hit.zone;
        resizeStart_ = *comment;
        resizeBox_ = *comment;
    } else {
        leftGesture_ = LeftGesture::Marquee;
        // 움직이지 않은 Shift 클릭은 가까운 끝 핀을 표시한다(GD-V129).
        pressWire_ =
            hit.kind == GraphHitKind::Wire ? Optional<GraphHit>(hit) : Optional<GraphHit>();
        marqueeStart_ = graphPoint;
        marqueeEnd_ = graphPoint;
    }

    return {.handled = true, .capture = true};
}

ui::PointerReply GraphCanvas::MoveLeftGesture(const ui::PointerEvent& event, Vec2 local) noexcept {
    const Vec2 windowDelta = event.hasDelta ? event.delta : event.position - leftLastWindow_;
    leftLastWindow_ = event.position;
    leftTravel_ += GestureLength(windowDelta);
    if (leftGesture_ == LeftGesture::Ended) {
        return {.handled = true};
    }

    // 화살표 줄 단추는 drag·자동 pan이 없다. 줄 밖이면 바탕을 끄고 다시 들어오면 켠다(UE 단추).
    if (leftGesture_ == LeftGesture::ButtonPress) {
        SetButtonLook(pressNode_, pressButton_,
                      ButtonUnder(local, pressNode_, pressButton_)
                          ? GraphAdvancedArrowState::Pressed
                          : GraphAdvancedArrowState::Normal);
        return {.handled = true};
    }

    // 표시도 끌지 않는다. 놓을 때 정한다.
    if (leftGesture_ == LeftGesture::NodeMarkPress) {
        return {.handled = true};
    }

    // 자르기 선은 보기가 따라가지 않는다(GD-V128). 걸린 선은 배치가 정한다.
    if (leftGesture_ == LeftGesture::Slice) {
        sliceEnd_ = view_.PanelToGraph(local);
        InvalidateArrangement();
        return {.handled = true};
    }

    if (leftGesture_ == LeftGesture::PinMark) {
        if (leftTravel_ > ui::PointerDragThreshold) {
            StartPinCopy(local);
        }

        return {.handled = true};
    }

    // 가장자리 자동 pan이다(이동 사건마다 한 번, dead zone 검사 앞 — UE OnMouseMove
    // UpdateViewOffset 959행).
    const Vec2 pan = ComputeGraphEdgePan(local, GetGeometry().size);
    if (pan.x != 0.0f || pan.y != 0.0f) {
        fitPending_ = false;
        view_.Pan(Vec2{-pan.x, -pan.y});
        ViewChanged();
    }

    // 연결 drag는 문턱이 없다(누를 때부터 미리보기 선 — UE BeginDragDrop).
    if (leftGesture_ == LeftGesture::Connect) {
        // 밖에서(셸 CancelDocumentInteractions) 옮기기 bracket이 취소됐으면 몸짓을 끝낸다(GD-V42 —
        // 다시 열지 않는다).
        if (connectMove_ && (model_.Get() == nullptr || model_->InteractionOwner() != this)) {
            Log::Info(LogGraphView,
                      "A graph canvas pin link move was cancelled outside the canvas; the drag "
                      "ends");
            connectMove_ = false;
            ResetLeftGesture();
            leftGesture_ = LeftGesture::Ended;
            return {.handled = true};
        }

        MoveConnect(local);
        return {.handled = true};
    }

    if (leftTravel_ <= ui::PointerDragThreshold) {
        return {.handled = true};
    }

    if (leftGesture_ == LeftGesture::Relink) {
        MoveRelink(local);
        return {.handled = true};
    }

    if (leftGesture_ == LeftGesture::BorderPress) {
        StartBorderConnect(local);
        return {.handled = true};
    }

    const Vec2 graphCursor = view_.PanelToGraph(local);
    if (leftGesture_ == LeftGesture::NodePress) {
        // drag 시작 선택은 이 이동 사건의 수식키다(UE StartDraggingNode 978행).
        StartNodeDrag(GraphPointerModifiers{ControlDown(event.userId), ShiftDown(event.userId),
                                            AltDown(event.userId)});
    } else if (leftGesture_ == LeftGesture::CommentEdgePress) {
        StartCommentResize();
    }

    if (leftGesture_ == LeftGesture::NodeDrag) {
        UpdateNodeDrag(graphCursor);
    } else if (leftGesture_ == LeftGesture::CommentResize) {
        UpdateCommentResize(graphCursor);
    } else if (leftGesture_ == LeftGesture::Marquee) {
        UpdateMarquee(graphCursor);
    }

    return {.handled = true};
}

Result<void> GraphCanvas::SelectPressed(bool drag,
                                        const GraphPointerModifiers& modifiers) noexcept {
    OrderedSet<Guid> nodes(allocator_);
    OrderedSet<Guid> comments(allocator_);
    if (auto copied = CopySelectionSet(selection_, nodes); !copied) {
        return copied;
    }

    if (auto copied = CopySelectionSet(commentSelection_, comments); !copied) {
        return copied;
    }

    OrderedSet<Guid>& pressed = pressIsComment_ ? comments : nodes;
    // 누른 것 하나만 남기는 경우다(더하기·뒤집기도 아니고, 이미 고른 것을 끄는 것도 아니다).
    const bool alone =
        !modifiers.control && !modifiers.shift && !(drag && pressed.Contains(pressNode_));
    if (auto applied = drag ? ApplyNodeDragStart(pressed, pressNode_, modifiers)
                            : ApplyNodeClick(pressed, pressNode_, modifiers);
        !applied) {
        return applied;
    }

    if (alone) {
        (pressIsComment_ ? nodes : comments).Clear();
    }

    CommitSelection(Move(nodes), Move(comments));
    return Result<void>::Success();
}

void GraphCanvas::StartNodeDrag(const GraphPointerModifiers& modifiers) noexcept {
    CancelNodeRenameTimer();
    // 선택 먼저다(UE StartDraggingNode — 읽기 전용이어도 선택은 바뀐다).
    if (auto selected = SelectPressed(true, modifiers); !selected) {
        Log::Warning(LogGraphView, "A graph canvas could not select the dragged node ({Error})",
                     ErrorCodeName(selected.Error()));
        leftGesture_ = LeftGesture::Ended;
        return;
    }

    // 선택 처리기가 몸짓을 취소했거나 모델·그래프를 바꿨으면 여기서 멈춘다.
    if (leftGesture_ != LeftGesture::NodePress) {
        return;
    }

    // 연결 노드는 화살표에 붙어 있어 끌어도 고르기만 한다(11.4.23절 GD-V169).
    if (IsReadOnly() || (!pressIsComment_ && IsLinkNode(pressNode_))) {
        leftGesture_ = LeftGesture::Ended;
        return;
    }

    // Shift를 누른 채 끌기 시작하면 상자만 옮긴다(GD-V93).
    if (auto collected = CollectMovedPlaces(!modifiers.shift, dragNodes_, dragComments_);
        !collected) {
        Log::Warning(LogGraphView, "A graph canvas could not start a node drag ({Error})",
                     ErrorCodeName(collected.Error()));
        ResetLeftGesture();
        leftGesture_ = LeftGesture::Ended;
        return;
    }

    bool anchored = false;
    for (const DragNode& node : pressIsComment_ ? dragComments_ : dragNodes_) {
        if (node.node == pressNode_) {
            dragAnchorStart_ = node.start;
            anchored = true;
            break;
        }
    }

    const usize movedNodes = PlacedSelectionCount();
    const Text title =
        movedNodes == 0 ? MoveCommentsTitle(commentSelection_.Count()) : MoveNodesTitle(movedNodes);
    const GraphEditResult begun =
        anchored ? model_->BeginInteraction(title, this) : GraphEditResult{};
    if (!anchored || !begun.IsSuccess()) {
        Log::Warning(LogGraphView,
                     "A graph canvas could not open a node drag ({Error}, issue {Issue})",
                     ErrorCodeName(anchored ? begun.error : ErrorCode::NotFound),
                     static_cast<uint32>(begun.issue));
        ResetLeftGesture();
        leftGesture_ = LeftGesture::Ended;
        return;
    }

    leftGesture_ = LeftGesture::NodeDrag;
    dragDelta_ = Vec2{};
}

void GraphCanvas::UpdateNodeDrag(Vec2 graphCursor) noexcept {
    // 밖에서(셸 CancelDocumentInteractions) bracket이 취소됐으면 몸짓을 끝낸다(다시 열지 않는다).
    if (model_.Get() == nullptr || model_->InteractionOwner() != this) {
        ResetLeftGesture();
        leftGesture_ = LeftGesture::Ended;
        return;
    }

    // 기준 노드를 격자에 맞추고 다른 노드는 같은 차만큼 옮긴다(UE SNodePanel 969–1018행).
    const Vec2 delta = SnapToGraphGrid(graphCursor - grabOffset_) - dragAnchorStart_;
    if (delta == dragDelta_) {
        return;
    }

    nodegraph::GraphCommandList list(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            Log::Warning(LogGraphView, "A graph canvas could not read its model to drag ({Error})",
                         ErrorCodeName(read.Error()));
            return;
        }

        Result<void> appended = AppendMoves(read.Value(), dragNodes_.View(), delta, list);
        if (appended) {
            appended = AppendCommentMoves(read.Value(), dragComments_.View(), delta, list);
        }

        if (!appended) {
            Log::Warning(LogGraphView, "A graph canvas could not build a node move ({Error})",
                         ErrorCodeName(appended.Error()));
            return;
        }
    }

    if (SendDragUpdate(list)) {
        dragDelta_ = delta;
    }
}

bool GraphCanvas::SendDragUpdate(const nodegraph::GraphCommandList& list) noexcept {
    // 실패한 이동은 버린다(bracket은 열린 채 — 다음 이동이 다시 시도한다). 로그는 몸짓마다 한
    // 번이다(이동마다 쌓이지 않게).
    const GraphEditResult updated = model_->UpdateInteraction(this, list);
    if (!updated.IsSuccess() && !dragWarned_) {
        dragWarned_ = true;
        Log::Warning(LogGraphView,
                     "A graph canvas could not update its drag ({Error}, issue {Issue})",
                     ErrorCodeName(updated.error), static_cast<uint32>(updated.issue));
    }

    return updated.IsSuccess();
}

void GraphCanvas::UpdateMarquee(Vec2 graphCursor) noexcept {
    marqueeEnd_ = graphCursor;
    const Optional<Box2<float>> box = MarqueeBox();
    if (!box) {
        return;
    }

    // 측정 상자가 사각형과 겹치는 노드다(UE FindNodesAffectedByMarquee — 측정 전 노드는 뺀다).
    OrderedSet<Guid> affected(allocator_);
    Array<Guid> touched(allocator_);
    if (nodeLayer_.Get() != nullptr) {
        if (auto collected = nodeLayer_->CollectNodes(*box, touched); !collected) {
            Log::Warning(LogGraphView, "A graph canvas could not update its marquee ({Error})",
                         ErrorCodeName(collected.Error()));
            return;
        }
    }

    for (const Guid& node : touched) {
        if (auto added = affected.Add(Guid(node)); !added) {
            Log::Warning(LogGraphView, "A graph canvas could not update its marquee ({Error})",
                         ErrorCodeName(added.Error()));
            return;
        }
    }

    // 주석은 제목 띠로 본다(UE GetDesiredSizeForMarquee — 몸통 안에서 노드만 고를 수 있게).
    OrderedSet<Guid> affectedComments(allocator_);
    for (usize index = 0; index < CommentElementCount(); ++index) {
        const Guid comment = commentLayer_->CommentAt(index)->CommentId();
        const Optional<Box2<float>> title = CommentTitleBounds(comment);
        if (!title || !title->Overlaps(*box)) {
            continue;
        }

        if (auto added = affectedComments.Add(Guid(comment)); !added) {
            Log::Warning(LogGraphView, "A graph canvas could not update its marquee ({Error})",
                         ErrorCodeName(added.Error()));
            return;
        }
    }

    const GraphMarqueeMode mode =
        MarqueeModeFor(GraphPointerModifiers{pressControl_, pressShift_, pressAlt_});
    Result<void> applied = ApplyMarquee(selection_, affected, mode, preview_);
    if (applied) {
        applied = ApplyMarquee(commentSelection_, affectedComments, mode, commentPreview_);
    }

    if (!applied) {
        Log::Warning(LogGraphView, "A graph canvas could not preview its marquee ({Error})",
                     ErrorCodeName(applied.Error()));
        return;
    }

    previewActive_ = true;
    ApplySelectionLook();
}

ui::PointerReply GraphCanvas::EndLeftGesture(const ui::PointerEvent& event) noexcept {
    const ui::PointerReply reply{.handled = true, .releaseCapture = true};
    if (leftGesture_ == LeftGesture::ButtonPress) {
        // 놓을 때 단추 위면 그 일을 한다(UE 단추 — 놓을 때 정한다). 바탕은 Normal로 둔다 — 펼치면
        // 줄이 핀 줄만큼 내려가 포인터가 더는 줄 위가 아닐 수 있다. hover 바탕은 다음 포인터
        // 이동(다시 배치한 뒤의 합성 이동 포함)이 새 줄로 정한다.
        const Guid node = pressNode_;
        const GraphNodeButton button = pressButton_;
        const Optional<Vec2> local = Local(event.position);
        const bool over = local && ButtonUnder(*local, node, button);
        ResetLeftGesture();
        if (over) {
            PressButton(node, button, event.userId);
        }

        return reply;
    }

    if (leftGesture_ == LeftGesture::NodeMarkPress) {
        EndNodeMarkPress(event);
        return reply;
    }

    const bool deadZone = leftTravel_ <= ui::PointerDragThreshold;
    // 클릭 선택은 뗄 때의 수식키다(UE ClickedOnNode 1125행).
    const GraphPointerModifiers modifiers{ControlDown(event.userId), ShiftDown(event.userId),
                                          AltDown(event.userId)};
    switch (leftGesture_) {
    case LeftGesture::NodeDrag:
    case LeftGesture::CommentResize:
        FinishNodeDrag(true);
        break;
    case LeftGesture::Connect:
        if (const Optional<Vec2> local = Local(event.position)) {
            EndConnect(*local);
        }

        break;
    case LeftGesture::Relink:
        // 움직이지 않은 누름은 아무 일도 하지 않는다.
        if (const Optional<Vec2> local = Local(event.position); local && !deadZone) {
            EndRelink(*local);
        }

        break;
    case LeftGesture::Slice:
        EndSlice(event);
        return reply;
    case LeftGesture::PinMark: {
        const GraphPinRef pin = pressPin_;
        const Optional<Vec2> local = Local(event.position);
        ResetLeftGesture();
        if (deadZone && local) {
            ClickMarkPin(pin, *local);
        }

        return reply;
    }
    case LeftGesture::NodePress:
    case LeftGesture::BorderPress:
    case LeftGesture::CommentEdgePress: {
        // 움직이지 않은 클릭이다(UE ClickedOnNode — 놓을 때 정한다).
        if (auto clicked = SelectPressed(false, modifiers); !clicked) {
            Log::Warning(LogGraphView, "A graph canvas could not select the clicked node ({Error})",
                         ErrorCodeName(clicked.Error()));
        }

        break;
    }
    case LeftGesture::Marquee: {
        if (deadZone || !previewActive_) {
            const Optional<Vec2> local = Local(event.position);
            // 연결선의 Shift 클릭은 가까운 끝 핀의 Shift 클릭이다(GD-V129 — 선택은 그대로다).
            if (deadZone && local && pressShift_ && !pressControl_ && !pressAlt_ && pressWire_ &&
                WiresEditable()) {
                const nodegraph::GraphEdge edge = pressWire_->edge;
                const GraphPinRef pin =
                    pressWire_->direction == nodegraph::PinDirection::Output
                        ? GraphPinRef{edge.fromNode, edge.fromPin, nodegraph::PinDirection::Output}
                        : GraphPinRef{edge.toNode, edge.toPin, nodegraph::PinDirection::Input};
                ResetLeftGesture();
                ClickMarkPin(pin, *local);
                return reply;
            }

            // 빈 곳·연결선 클릭은 선택을 비운다.
            if (deadZone) {
                ClearSelection();
                // 만들기는 몸짓이 끝난 상태에서 한다(주석 이름 칸 등이 몸짓 중이면 거부한다).
                ResetLeftGesture();
                if (local) {
                    (void)PlaceNodeByClick(*local, event.userId);
                }

                return reply;
            }

            break;
        }

        CommitMarquee();
        break;
    }
    default:
        break;
    }

    ResetLeftGesture();
    return reply;
}

void GraphCanvas::CommitMarquee() noexcept {
    OrderedSet<Guid> next(allocator_);
    OrderedSet<Guid> nextComments(allocator_);
    Result<void> copied = CopySelectionSet(preview_, next);
    if (copied) {
        copied = CopySelectionSet(commentPreview_, nextComments);
    }

    if (!copied) {
        Log::Warning(LogGraphView, "A graph canvas could not apply its marquee ({Error})",
                     ErrorCodeName(copied.Error()));
        return;
    }

    previewActive_ = false;
    preview_.Clear();
    commentPreview_.Clear();
    CommitSelection(Move(next), Move(nextComments));
}

bool GraphCanvas::YieldLeftGesture() noexcept {
    switch (leftGesture_) {
    case LeftGesture::Marquee:
        if (previewActive_) {
            CommitMarquee();
        }

        break;
    case LeftGesture::NodeDrag:
    case LeftGesture::CommentResize:
        FinishNodeDrag(true);
        break;
    case LeftGesture::NodePress:
    case LeftGesture::BorderPress:
    case LeftGesture::CommentEdgePress:
    case LeftGesture::Ended:
        // 아직 아무 일도 하지 않았거나 이미 끝났다.
        break;
    default:
        return false;
    }

    ResetLeftGesture();
    return true;
}

ui::KeyReply GraphCanvas::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    if (leftGesture_ == LeftGesture::Slice) {
        // Alt를 떼거나 다시 누르면 자르기 선이 사라지고 나타난다(GD-V128).
        InvalidateArrangement();
    }

    if (key.input.type != input::InputEventType::KeyDown) {
        TrackNodeKey(key);
        return Element::OnKeyEvent(key);
    }

    CancelNodeRenameTimer();

    // 키 초점이 캔버스 안 하위 요소(핀 값 편집기)면 캔버스 명령이 아니다(거기서 올라온 Delete·
    // Ctrl+A·Ctrl+C — 11.4.7절 GD-V56).
    if (const ui::Application* app = ui::Application::Find(*this); app != nullptr) {
        const SharedPtr<ui::Element> focus = app->GetFocus(key.user);
        for (const ui::Element* at = focus.Get(); at != nullptr && at != this; at = at->Parent()) {
            if (at->Parent() == this) {
                return Element::OnKeyEvent(key);
            }
        }
    }

    TrackNodeKey(key);
    // 선을 끄는 동안의 노드 키는 명령보다 먼저 본다(UE SGraphPanel::OnKeyDown).
    if (PlaceNodeOnWire(key)) {
        return ui::KeyReply::Handled();
    }

    // 편집 명령은 범위 목록이 정한다(바인딩이 키를 정하고 꺼진 명령은 키를 위로 넘긴다 — UE
    // SGraphEditorImpl::OnKeyDown ProcessCommandBindings, 11.4.8절 GD-V61).
    // GraphEditor 목록, Generic 목록 차례다(GD-V72 — 두 셋은 부모·자식이라 chord가 겹치지 않는다).
    // 실행이 SetCommands를 부르거나 캔버스를 내려도 목록이 Process 도중 부서지지 않게 쥔다.
    if (const SharedPtr<ui::CommandList> graphEditorCommands = graphEditorCommands_;
        graphEditorCommands.Get() != nullptr &&
        graphEditorCommands->Process(key.chord, key.input.repeat)) {
        return ui::KeyReply::Handled();
    }

    if (const SharedPtr<ui::CommandList> commands = commands_;
        commands.Get() != nullptr && commands->Process(key.chord, key.input.repeat)) {
        return ui::KeyReply::Handled();
    }

    const ui::KeyChord& chord = key.chord;
    const bool plain = !chord.control && !chord.shift && !chord.alt && !chord.super;
    const bool editable = !IsReadOnly() && leftGesture_ == LeftGesture::None &&
                          (!selection_.IsEmpty() || !commentSelection_.IsEmpty());
    switch (key.input.key) {
    case input::Key::Escape:
        // 몸짓 중이면 쥔 수식키와 상관없이 취소한다(Ctrl 옮기기·Shift 복사 drag — UE drag-drop
        // Escape도 수식키를 보지 않는다).
        if ((plain || (leftGesture_ != LeftGesture::None && leftGesture_ != LeftGesture::Ended)) &&
            CancelInteraction()) {
            return ui::KeyReply::Handled();
        }

        // 핀 표시를 지운다(GD-V129).
        if (plain && markedPin_) {
            SetMarkedPin({});
            return ui::KeyReply::Handled();
        }

        break;
    case input::Key::Backspace:
        // Delete의 보조 키다. 고른 것이 있으면 부모로 가지 않는다(11.4.20절 GD-V157). 누르고 있어
        // 되풀이된 키는 방금 지운 뒤의 것일 수 있어 보지 않는다.
        if (plain && !key.input.repeat && selection_.IsEmpty() && commentSelection_.IsEmpty() &&
            Navigate(GraphNavigation::Parent)) {
            return ui::KeyReply::Handled();
        }

        break;
    case input::Key::Home:
        if (plain) {
            (void)FitSelection();
            return ui::KeyReply::Handled();
        }

        break;
    case input::Key::Left:
    case input::Key::Right:
    case input::Key::Up:
    case input::Key::Down: {
        if (!plain || !editable) {
            break;
        }

        // 격자 한 칸이다(UE SGraphPanel::UpdateSelectedNodesPositions — GridSnapSize).
        const Vec2 step = key.input.key == input::Key::Left    ? Vec2{-GraphSnapGridSize, 0.0f}
                          : key.input.key == input::Key::Right ? Vec2{GraphSnapGridSize, 0.0f}
                          : key.input.key == input::Key::Up    ? Vec2{0.0f, -GraphSnapGridSize}
                                                               : Vec2{0.0f, GraphSnapGridSize};
        const GraphEditResult nudged = NudgeSelection(step);
        if (!nudged.IsSuccess()) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not nudge its selection ({Error}, issue {Issue})",
                         ErrorCodeName(nudged.error), static_cast<uint32>(nudged.issue));
        }

        return ui::KeyReply::Handled();
    }
    default:
        break;
    }

    return Element::OnKeyEvent(key);
}

void GraphCanvas::RecordPress(const ui::PointerEvent& event) noexcept {
    pressSource_ = event.source;
    pressUser_ = event.userId;
    pressPointer_ = event.pointerId;
    leftTravel_ = 0.0f;
    leftLastWindow_ = event.position;
}

bool GraphCanvas::IsPressPointer(const ui::PointerEvent& event) const noexcept {
    return event.source == pressSource_ && event.userId == pressUser_ &&
           event.pointerId == pressPointer_;
}

bool GraphCanvas::ShiftDown(uint32 user) const noexcept {
    const ui::Application* app = ui::Application::Find(*this);
    return app != nullptr && app->IsShiftDown(user);
}

bool GraphCanvas::AltDown(uint32 user) const noexcept {
    const ui::Application* app = ui::Application::Find(*this);
    return app != nullptr && app->IsAltDown(user);
}

} // namespace rocks::editor
