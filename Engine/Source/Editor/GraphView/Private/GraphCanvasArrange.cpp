#include "GraphCommentArrange.h"
#include "GraphEditorCommandText.h"
#include "GraphGestureRules.h"
#include "GraphLayoutLookup.h"
#include "GraphViewLog.h"

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <GraphView/GraphCanvas.h>
#include <GraphView/GraphEditorCommandIds.h>
#include <GraphView/GraphNodeElement.h>
#include <Localization/Loc.h>
#include <NodeGraph/GraphTraversal.h>
#include <NodeGraphTools/GraphArrange.h>
#include <NodeGraphTools/GraphAutoLayout.h>
#include <UiFramework/Menus/MenuBuilder.h>

#include <Base/InitializerList.h>

// 노드 정리 명령이다(Docs/Design/NodeGraph 11.4.9절 NG6a GD-V81–GD-V87 — 정렬·분배·쌓기·곧게
// 펴기·자동 배치·상하류 선택, 명령 매핑과 노드·핀 메뉴 항목).

namespace rocks::editor {

namespace {

// 명령마다 필요한 선택 수다(노드와 주석 — 주석이 데리고 가는 것은 세지 않는다)(UE FAlignmentHelper
// > 1, DistributeNodes > 2, StackNodes > 1).
constexpr usize ArrangeAlignMinimum = 2;
constexpr usize ArrangeDistributeMinimum = 3;
constexpr usize ArrangeStackMinimum = 2;
constexpr usize ArrangeAutoMinimum = 2;
// 가로 쌓기 간격 배수다(UE StackNodes — 가로는 격자의 두 배).
constexpr float ArrangeStackHorizontalFactor = 2.0f;

constexpr TextLiteral ArrangeAlignmentMenu = Loc("GraphView.ContextMenu.Alignment", "Alignment");
constexpr TextLiteral ArrangeAlignHeading = Loc("GraphView.ContextMenu.AlignHeading", "Align");
constexpr TextLiteral ArrangeDistributionHeading =
    Loc("GraphView.ContextMenu.DistributionHeading", "Distribution");
constexpr TextLiteral ArrangeStackHeading = Loc("GraphView.ContextMenu.StackHeading", "Stack");
constexpr TextLiteral ArrangeStraightenMenu =
    Loc("GraphView.ContextMenu.StraightenConnection", "Straighten Connection...");
constexpr TextLiteral ArrangeStraightenAll =
    Loc("GraphView.ContextMenu.StraightenAllPinConnections", "Straighten All Pin Connections");

GraphEditResult ArrangeFailure(ErrorCode error) noexcept {
    GraphEditResult result;
    result.status = CommandStatus::Failed;
    result.error = error;
    return result;
}

bool ArrangeEdgeTouches(const nodegraph::GraphEdge& edge, const GraphPinRef& pin) noexcept {
    return pin.direction == nodegraph::PinDirection::Input
               ? edge.toNode == pin.node && edge.toPin == pin.pin
               : edge.fromNode == pin.node && edge.fromPin == pin.pin;
}

TextLiteral ArrangeAlignTitle(nodegraph::GraphAlignment alignment) noexcept {
    switch (alignment) {
    case nodegraph::GraphAlignment::Top:
        return GraphAlignTopText;
    case nodegraph::GraphAlignment::Middle:
        return GraphAlignMiddleText;
    case nodegraph::GraphAlignment::Bottom:
        return GraphAlignBottomText;
    case nodegraph::GraphAlignment::Left:
        return GraphAlignLeftText;
    case nodegraph::GraphAlignment::Center:
        return GraphAlignCenterText;
    case nodegraph::GraphAlignment::Right:
        return GraphAlignRightText;
    }

    return GraphAlignTopText;
}

// 실행 실패를 남긴다(메뉴·키 경로 — 직접 부른 쪽은 결과를 본다).
void ArrangeLogResult(StringView action, const GraphEditResult& result) noexcept {
    if (!result.IsSuccess() && result.status != CommandStatus::Rejected) {
        Log::Warning(LogGraphView, "A graph canvas could not {Action} ({Error}, issue {Issue})",
                     action, ErrorCodeName(result.error), static_cast<uint32>(result.issue));
    }
}

} // namespace

GraphEditResult GraphCanvas::RefusedEdit() const noexcept {
    if (model_.Get() == nullptr) {
        return ArrangeFailure(ErrorCode::NotReady);
    }

    // 모델과 같은 거부 모양이다(읽기 전용 ReadOnly·DependencyFailed, 몸짓 중 Busy·Busy).
    GraphEditResult refused;
    refused.status = CommandStatus::Rejected;
    const bool readOnly = IsReadOnly();
    refused.issue = readOnly ? CommandIssue::ReadOnly : CommandIssue::Busy;
    refused.error = readOnly ? ErrorCode::DependencyFailed : ErrorCode::Busy;
    return refused;
}

Optional<GraphEditResult> GraphCanvas::ArrangeGate(StringView action) const noexcept {
    if (model_.Get() == nullptr) {
        return ArrangeFailure(ErrorCode::NotReady);
    }

    if (!EditReady(action, true, false)) {
        return RefusedEdit();
    }

    return {};
}

Result<void> GraphCanvas::CollectSelectedInGraph(const nodegraph::Graph& graph,
                                                 Array<Guid>& out) const noexcept {
    out.Clear();
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (!selection_.Contains(node.id)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(Guid(node.id)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphCanvas::CollectArrangeNodes(const GraphViewRead& read, Span<const Guid> ids,
                                              Array<nodegraph::ArrangeNode>& out) const noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(ids.Size()); !reserved) {
        return reserved;
    }

    HashMap<Guid, const nodegraph::NodeLayout*> layouts(allocator_);
    if (auto built = BuildNodeLayoutLookup(read.Layout(), graph_, layouts); !built) {
        return built;
    }

    for (const Guid& id : ids) {
        const NodeEntry* entry = nodes_.Find(id);
        const GraphNodeElement* element =
            entry != nullptr && !nodeRebuildPending_ ? entry->element.Get() : nullptr;
        const Vec2 size = element != nullptr ? element->Layout().size : Vec2{};
        if (element == nullptr || size.x <= 0.0f || size.y <= 0.0f) {
            // 배치 전 첫 frame이거나(모델을 바꾼 뒤 포함) 노드 Element를 만들지 못했다 — 짐작한
            // 크기로 놓지 않는다.
            Log::Warning(LogGraphView,
                         "A graph canvas cannot arrange graph node {Node} before it is measured",
                         id);
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        // 위치는 모델 배치다(요소 위치는 다음 배치에서야 따라온다 — 이어 부른 명령이 낡은 자리를
        // 보지 않는다). 배치가 없는 노드는 요소 자리다(그리는 자리와 같다).
        const nodegraph::NodeLayout* const* layout = layouts.Find(id);
        const Vec2 position = layout != nullptr ? (*layout)->position : element->GraphPosition();
        (void)out.TryPushBack(nodegraph::ArrangeNode{id, position, size});
    }

    return Result<void>::Success();
}

bool GraphCanvas::MakeArrangeLink(const nodegraph::GraphEdge& edge,
                                  nodegraph::ArrangeLink& out) const noexcept {
    if (IsLinkNode(edge.fromNode) || IsLinkNode(edge.toNode)) {
        return false;
    }

    const PinSlot from =
        FindPinSlot(GraphPinRef{edge.fromNode, edge.fromPin, nodegraph::PinDirection::Output});
    const PinSlot to =
        FindPinSlot(GraphPinRef{edge.toNode, edge.toPin, nodegraph::PinDirection::Input});
    if (from.node == nullptr || to.node == nullptr ||
        from.index >= from.node->Layout().outputs.Size() ||
        to.index >= to.node->Layout().inputs.Size()) {
        // 끝 핀 줄이 없는 연결은 그려지지 않는다(배치가 경고를 남긴다) — 곧게 펼 선이 없다.
        return false;
    }

    out = nodegraph::ArrangeLink{edge.fromNode, from.node->Layout().outputs[from.index].endpoint.y,
                                 edge.toNode, to.node->Layout().inputs[to.index].endpoint.y};
    return true;
}

Result<void> GraphCanvas::CollectArrangeLinks(const nodegraph::Graph& graph, Span<const Guid> ids,
                                              Array<nodegraph::ArrangeLink>& out) const noexcept {
    out.Clear();
    HashSet<Guid> members(allocator_);
    for (const Guid& id : ids) {
        if (auto added = members.Add(Guid(id)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (!members.Contains(edge.fromNode) || !members.Contains(edge.toNode)) {
            continue;
        }

        nodegraph::ArrangeLink link;
        if (!MakeArrangeLink(edge, link)) {
            continue;
        }

        if (auto pushed = out.TryPushBack(link); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Optional<nodegraph::GraphEdge>
GraphCanvas::HoveredStraightenEdge(const GraphViewRead& read,
                                   const nodegraph::Graph& graph) const noexcept {
    if (!hoveredPin_) {
        return {};
    }

    const GraphPinRef& pin = *hoveredPin_;
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (node.id == pin.node && read.Registry().IsReroute(node.type)) {
            // 재경유 핀은 대체에 쓰지 않는다(UE ShouldDrawNodeAsControlPointOnly knot 제외).
            return {};
        }
    }

    Optional<nodegraph::GraphEdge> found;
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (!ArrangeEdgeTouches(edge, pin) || IsLinkNode(edge.fromNode) ||
            IsLinkNode(edge.toNode)) {
            continue;
        }

        if (found) {
            return {};
        }

        found = edge;
    }

    return found;
}

GraphEditResult GraphCanvas::ApplyArranged(Span<const nodegraph::ArrangedPosition> nodes,
                                           Span<const DragNode> commentPlaces,
                                           Span<const GraphBoxItem> commentBoxes, const Text& title,
                                           StringView action) noexcept {
    if (nodes.IsEmpty() && commentPlaces.IsEmpty() && commentBoxes.IsEmpty()) {
        return {};
    }

    Array<DragNode> places(allocator_);
    if (auto reserved = places.TryReserve(nodes.Size()); !reserved) {
        return ArrangeFailure(reserved.Error());
    }

    for (const nodegraph::ArrangedPosition& entry : nodes) {
        (void)places.TryPushBack(DragNode{entry.node, entry.position});
    }

    nodegraph::GraphCommandList list(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            return ArrangeFailure(read.Error());
        }

        if (auto appended = AppendMoves(read.Value(), places.View(), Vec2{}, list); !appended) {
            return ArrangeFailure(appended.Error());
        }

        if (auto appended = AppendCommentMoves(read.Value(), commentPlaces, Vec2{}, list);
            !appended) {
            return ArrangeFailure(appended.Error());
        }

        if (auto appended = AppendCommentBoxes(read.Value(), commentBoxes, list); !appended) {
            return ArrangeFailure(appended.Error());
        }
    }

    // 실행 중 통지가 모델을 바꿀 수 있어 지역 참조로 쥔다.
    const SharedPtr<GraphViewModel> model = model_;
    const GraphEditResult executed = model->Execute(list, title);
    if (!executed.IsSuccess()) {
        Log::Warning(LogGraphView, "A graph canvas could not {Action} ({Error}, issue {Issue})",
                     action, ErrorCodeName(executed.error), static_cast<uint32>(executed.issue));
    }

    return executed;
}

Result<void> GraphCanvas::CollectArrangeGroups(const GraphViewRead& read,
                                               const nodegraph::Graph& graph,
                                               Array<GraphBoxItem>& outNodes,
                                               Array<GraphBoxItem>& outComments,
                                               GraphArrangeGroups& out) const noexcept {
    if (auto collected = CollectGraphBoxes(read, outNodes, outComments); !collected) {
        return collected;
    }

    Array<Guid> ids(allocator_);
    if (auto collected = CollectPlacedSelection(graph, ids); !collected) {
        return collected;
    }

    OrderedSet<Guid> chosen(allocator_);
    for (const Guid& id : ids) {
        if (auto added = chosen.Add(Guid(id)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return GroupGraphArrangeItems(outNodes.View(), outComments.View(), chosen, commentSelection_,
                                  out);
}

GraphEditResult GraphCanvas::ArrangeSelected(StringView action, usize minimum, const Text& title,
                                             nodegraph::GraphAlignment alignment,
                                             Optional<Guid> cardinal,
                                             Optional<nodegraph::GraphAxis> distribute,
                                             Optional<nodegraph::GraphAxis> stack) noexcept {
    if (Optional<GraphEditResult> refused = ArrangeGate(action)) {
        return *refused;
    }

    Array<nodegraph::ArrangeNode> items(allocator_);
    Array<GraphBoxItem> nodeBoxes(allocator_);
    Array<GraphBoxItem> commentBoxes(allocator_);
    GraphArrangeGroups groups(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            return ArrangeFailure(read.Error());
        }

        const nodegraph::Graph* graph = read.Value().View().FindGraph(graph_);
        if (graph == nullptr) {
            return {};
        }

        if (auto grouped =
                CollectArrangeGroups(read.Value(), *graph, nodeBoxes, commentBoxes, groups);
            !grouped) {
            return ArrangeFailure(grouped.Error());
        }

        usize placedNodes = 0;
        for (const nodegraph::GraphNode& node : graph->nodes) {
            placedNodes += IsLinkNode(node.id) ? 0 : 1;
        }

        if (!groups.comments.IsEmpty() && nodeBoxes.Size() < placedNodes) {
            // 재지 않은 노드는 주석 안에 있는지 알 수 없다. 내용을 두고 상자만 옮기지 않는다.
            Log::Warning(LogGraphView,
                         "A graph canvas cannot arrange comments before every node is measured");
            return ArrangeFailure(ErrorCode::NotReady);
        }

        if (auto measured = CollectArrangeNodes(read.Value(), groups.nodes.View(), items);
            !measured) {
            return ArrangeFailure(measured.Error());
        }
    }

    for (const GraphBoxItem& comment : commentBoxes) {
        if (!groups.comments.Contains(comment.id)) {
            continue;
        }

        if (auto pushed = items.TryPushBack(
                nodegraph::ArrangeNode{comment.id, comment.box.min, comment.box.Size()});
            !pushed) {
            return ArrangeFailure(pushed.Error());
        }
    }

    if (items.Size() < minimum) {
        return {};
    }

    // 메뉴를 연 것이 주석을 따라가면 그 주석이 기준이다. 정리하지 않는 것이면 기준이 없다.
    if (cardinal) {
        if (const Guid* leader = groups.followers.Find(*cardinal)) {
            cardinal = *leader;
        }

        bool arranged = false;
        for (const nodegraph::ArrangeNode& item : items) {
            arranged = arranged || item.node == *cardinal;
        }

        if (!arranged) {
            cardinal = {};
        }
    }

    Array<nodegraph::ArrangedPosition> moved(allocator_);
    Result<void> computed = Result<void>::Success();
    if (distribute) {
        computed = nodegraph::DistributeNodes(items.View(), *distribute, allocator_, moved);
    } else if (stack) {
        const float padding = *stack == nodegraph::GraphAxis::Horizontal
                                  ? GraphSnapGridSize * ArrangeStackHorizontalFactor
                                  : GraphSnapGridSize;
        computed = nodegraph::StackNodes(items.View(), *stack, padding, allocator_, moved);
    } else {
        computed = nodegraph::AlignNodes(items.View(), alignment, cardinal, allocator_, moved);
    }

    if (!computed) {
        Log::Warning(LogGraphView, "A graph canvas could not work out how to {Action} ({Error})",
                     action, ErrorCodeName(computed.Error()));
        return ArrangeFailure(computed.Error());
    }

    // 스스로 자리를 정한 것은 셈한 자리 그대로다(옮긴 거리를 더해 다시 만들면 float 반올림으로 맞춘
    // 자리가 어긋난다). 데리고 가는 것은 옮긴 거리만큼 따라간다.
    struct ArrangedShift {
        Vec2 position;
        Vec2 shift;
    };

    HashMap<Guid, ArrangedShift> arranged(allocator_);
    for (const nodegraph::ArrangeNode& item : items) {
        for (const nodegraph::ArrangedPosition& entry : moved) {
            if (!(entry.node == item.node)) {
                continue;
            }

            if (auto inserted = arranged.Insert(
                    Guid(item.node), ArrangedShift{entry.position, entry.position - item.position});
                !inserted) {
                return ArrangeFailure(inserted.Error());
            }
        }
    }

    const auto placeOf = [&groups, &arranged](const GraphBoxItem& item) noexcept -> Optional<Vec2> {
        const Guid* leader = groups.followers.Find(item.id);
        const ArrangedShift* found = arranged.Find(leader != nullptr ? *leader : item.id);
        if (found == nullptr) {
            return {};
        }

        return leader != nullptr ? item.box.min + found->shift : found->position;
    };
    Array<nodegraph::ArrangedPosition> places(allocator_);
    for (const GraphBoxItem& node : nodeBoxes) {
        const Optional<Vec2> place = placeOf(node);
        if (!place) {
            continue;
        }

        if (auto pushed = places.TryPushBack(nodegraph::ArrangedPosition{node.id, *place});
            !pushed) {
            return ArrangeFailure(pushed.Error());
        }
    }

    // 크기는 건드리지 않는다.
    Array<DragNode> placedComments(allocator_);
    for (const GraphBoxItem& comment : commentBoxes) {
        const Optional<Vec2> place = placeOf(comment);
        if (!place) {
            continue;
        }

        if (auto pushed = placedComments.TryPushBack(DragNode{comment.id, *place}); !pushed) {
            return ArrangeFailure(pushed.Error());
        }
    }

    return ApplyArranged(places.View(), placedComments.View(), {}, title, action);
}

GraphEditResult GraphCanvas::AlignSelection(nodegraph::GraphAlignment alignment,
                                            Optional<Guid> cardinal) noexcept {
    return ArrangeSelected("align nodes", ArrangeAlignMinimum, Text(ArrangeAlignTitle(alignment)),
                           alignment, cardinal, {}, {});
}

GraphEditResult GraphCanvas::DistributeSelection(nodegraph::GraphAxis axis) noexcept {
    const TextLiteral title = axis == nodegraph::GraphAxis::Horizontal
                                  ? GraphDistributeHorizontallyText
                                  : GraphDistributeVerticallyText;
    return ArrangeSelected("distribute nodes", ArrangeDistributeMinimum, Text(title),
                           nodegraph::GraphAlignment::Top, {}, axis, {});
}

GraphEditResult GraphCanvas::StackSelection(nodegraph::GraphAxis axis) noexcept {
    const TextLiteral title = axis == nodegraph::GraphAxis::Horizontal ? GraphStackHorizontallyText
                                                                       : GraphStackVerticallyText;
    return ArrangeSelected("stack nodes", ArrangeStackMinimum, Text(title),
                           nodegraph::GraphAlignment::Top, {}, {}, axis);
}

GraphEditResult GraphCanvas::StraightenConnections() noexcept {
    constexpr StringView action = "straighten connections";
    if (Optional<GraphEditResult> refused = ArrangeGate(action)) {
        return *refused;
    }

    Array<nodegraph::ArrangeNode> nodes(allocator_);
    Array<nodegraph::ArrangeLink> links(allocator_);
    Optional<Guid> anchor;
    {
        auto read = model_->Read();
        if (!read) {
            return ArrangeFailure(read.Error());
        }

        const nodegraph::Graph* graph = read.Value().View().FindGraph(graph_);
        if (graph == nullptr) {
            return {};
        }

        Array<Guid> ids(allocator_);
        if (auto collected = CollectPlacedSelection(*graph, ids); !collected) {
            return ArrangeFailure(collected.Error());
        }

        if (auto linked = CollectArrangeLinks(*graph, ids.View(), links); !linked) {
            return ArrangeFailure(linked.Error());
        }

        if (links.IsEmpty()) {
            // 선택 연결이 없으면 마우스 아래 핀의 연결 하나다(UE — 핀 주인이 기준).
            const Optional<nodegraph::GraphEdge> hovered =
                HoveredStraightenEdge(read.Value(), *graph);
            nodegraph::ArrangeLink link;
            if (!hovered || !MakeArrangeLink(*hovered, link)) {
                return {};
            }

            (void)links.TryPushBack(link);
            anchor = hoveredPin_->node;
            ids.Clear();
            if (!ids.TryPushBack(Guid(hovered->fromNode)) ||
                !ids.TryPushBack(Guid(hovered->toNode))) {
                return ArrangeFailure(ErrorCode::OutOfMemory);
            }
        }

        if (auto measured = CollectArrangeNodes(read.Value(), ids.View(), nodes); !measured) {
            return ArrangeFailure(measured.Error());
        }
    }

    Array<nodegraph::ArrangedPosition> moved(allocator_);
    if (auto computed =
            nodegraph::StraightenConnections(nodes.View(), links.View(), anchor, allocator_, moved);
        !computed) {
        Log::Warning(LogGraphView, "A graph canvas could not work out how to {Action} ({Error})",
                     action, ErrorCodeName(computed.Error()));
        return ArrangeFailure(computed.Error());
    }

    return ApplyArranged(moved.View(), {}, {}, Text(GraphStraightenText), action);
}

GraphEditResult
GraphCanvas::StraightenPinConnections(const GraphPinRef& pin,
                                      Optional<nodegraph::GraphEdge> link) noexcept {
    constexpr StringView action = "straighten pin connections";
    if (Optional<GraphEditResult> refused = ArrangeGate(action)) {
        return *refused;
    }

    if (link && !ArrangeEdgeTouches(*link, pin)) {
        Log::Warning(LogGraphView,
                     "A graph canvas was asked to straighten a link that does not touch the "
                     "given pin of graph node {Node}",
                     pin.node);
        return ArrangeFailure(ErrorCode::InvalidArgument);
    }

    Array<nodegraph::ArrangeNode> nodes(allocator_);
    Array<nodegraph::ArrangeLink> links(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            return ArrangeFailure(read.Error());
        }

        const nodegraph::Graph* graph = read.Value().View().FindGraph(graph_);
        if (graph == nullptr) {
            return {};
        }

        Array<Guid> ids(allocator_);
        HashSet<Guid> seen(allocator_);
        const auto addId = [&ids, &seen](Guid id) noexcept -> Result<void> {
            auto added = seen.Add(Guid(id));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            return added.Value() == InsertOutcome::Inserted ? ids.TryPushBack(Guid(id))
                                                            : Result<void>::Success();
        };
        if (auto added = addId(pin.node); !added) {
            return ArrangeFailure(added.Error());
        }

        for (const nodegraph::GraphEdge& edge : graph->edges) {
            if (!ArrangeEdgeTouches(edge, pin) ||
                (link && !(edge.fromNode == link->fromNode && edge.fromPin == link->fromPin &&
                           edge.toNode == link->toNode && edge.toPin == link->toPin))) {
                continue;
            }

            nodegraph::ArrangeLink arranged;
            if (!MakeArrangeLink(edge, arranged)) {
                continue;
            }

            const Guid other = edge.fromNode == pin.node ? edge.toNode : edge.fromNode;
            if (auto added = addId(other); !added) {
                return ArrangeFailure(added.Error());
            }

            if (auto pushed = links.TryPushBack(arranged); !pushed) {
                return ArrangeFailure(pushed.Error());
            }
        }

        if (links.IsEmpty()) {
            return {};
        }

        if (auto measured = CollectArrangeNodes(read.Value(), ids.View(), nodes); !measured) {
            return ArrangeFailure(measured.Error());
        }
    }

    Array<nodegraph::ArrangedPosition> moved(allocator_);
    if (auto computed = nodegraph::StraightenConnections(nodes.View(), links.View(), pin.node,
                                                         allocator_, moved);
        !computed) {
        Log::Warning(LogGraphView, "A graph canvas could not work out how to {Action} ({Error})",
                     action, ErrorCodeName(computed.Error()));
        return ArrangeFailure(computed.Error());
    }

    return ApplyArranged(moved.View(), {}, {}, Text(GraphStraightenText), action);
}

Result<void> GraphCanvas::CollectAutoArrangeNodes(const GraphViewRead& read,
                                                  const nodegraph::Graph& graph,
                                                  Array<Guid>& out) const noexcept {
    out.Clear();
    const bool everything = selection_.IsEmpty() && commentSelection_.IsEmpty();
    OrderedSet<Guid> chosen(allocator_);
    if (auto copied = CopySelectionSet(selection_, chosen); !copied) {
        return copied;
    }

    if (!commentSelection_.IsEmpty()) {
        Array<GraphBoxItem> nodeBoxes(allocator_);
        Array<GraphBoxItem> commentBoxes(allocator_);
        if (auto collected = CollectGraphBoxes(read, nodeBoxes, commentBoxes); !collected) {
            return collected;
        }

        // 고른 주석의 안을 정리하라는 뜻이므로 함께 움직이는지(Group Mode)는 보지 않는다.
        for (GraphBoxItem& comment : commentBoxes) {
            comment.moveContents = true;
        }

        OrderedSet<Guid> held(allocator_);
        if (auto contained = CollectGraphCommentContents(nodeBoxes.View(), commentBoxes.View(),
                                                         commentSelection_, chosen, held);
            !contained) {
            return contained;
        }
    }

    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (IsLinkNode(node.id) || (!everything && !chosen.Contains(node.id))) {
            continue;
        }

        if (auto pushed = out.TryPushBack(Guid(node.id)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

GraphEditResult GraphCanvas::AutoArrange() noexcept {
    constexpr StringView action = "auto arrange nodes";
    if (Optional<GraphEditResult> refused = ArrangeGate(action)) {
        return *refused;
    }

    const bool everything = selection_.IsEmpty() && commentSelection_.IsEmpty();
    Array<nodegraph::ArrangeNode> nodes(allocator_);
    Array<nodegraph::ArrangeLink> links(allocator_);
    Array<GraphBoxItem> before(allocator_);
    Array<GraphBoxItem> comments(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            return ArrangeFailure(read.Error());
        }

        const nodegraph::Graph* graph = read.Value().View().FindGraph(graph_);
        if (graph == nullptr) {
            return {};
        }

        Array<Guid> ids(allocator_);
        if (auto collected = CollectAutoArrangeNodes(read.Value(), *graph, ids); !collected) {
            return ArrangeFailure(collected.Error());
        }

        if (ids.IsEmpty() || (!everything && ids.Size() < ArrangeAutoMinimum)) {
            return {};
        }

        if (auto measured = CollectArrangeNodes(read.Value(), ids.View(), nodes); !measured) {
            return ArrangeFailure(measured.Error());
        }

        if (auto linked = CollectArrangeLinks(*graph, ids.View(), links); !linked) {
            return ArrangeFailure(linked.Error());
        }

        if (auto linked = AppendLinkedArrangeLinks(*graph, ids.View(), links); !linked) {
            return ArrangeFailure(linked.Error());
        }

        if (auto collected = CollectGraphBoxes(read.Value(), before, comments); !collected) {
            return ArrangeFailure(collected.Error());
        }
    }

    Array<nodegraph::ArrangedPosition> placed(allocator_);
    if (auto computed =
            nodegraph::ComputeAutoLayout(nodes.View(), links.View(), {}, allocator_, placed);
        !computed) {
        Log::Warning(LogGraphView, "A graph canvas could not work out how to {Action} ({Error})",
                     action, ErrorCodeName(computed.Error()));
        return ArrangeFailure(computed.Error());
    }

    // 자리가 바뀐 노드만 배치를 바꾼다(모두 그대로면 undo 항목이 생기지 않는다).
    Array<nodegraph::ArrangedPosition> moved(allocator_);
    HashMap<Guid, Vec2> places(allocator_);
    for (usize i = 0; i < placed.Size(); ++i) {
        const Vec2 from = nodes[i].position;
        const Vec2 to = placed[i].position;
        if (from.x == to.x && from.y == to.y) {
            continue;
        }

        if (auto pushed = moved.TryPushBack(placed[i]); !pushed) {
            return ArrangeFailure(pushed.Error());
        }

        if (auto inserted = places.Insert(Guid(placed[i].node), Vec2(to)); !inserted) {
            return ArrangeFailure(inserted.Error());
        }
    }

    // 노드를 담은 주석은 새 자리에 다시 맞춘다(GD-V99).
    Array<GraphBoxItem> after(allocator_);
    if (auto reserved = after.TryReserve(before.Size()); !reserved) {
        return ArrangeFailure(reserved.Error());
    }

    for (const GraphBoxItem& node : before) {
        GraphBoxItem next = node;
        if (const Vec2* place = places.Find(node.id)) {
            next.box = Box2<float>(*place, *place + node.box.Size());
        }

        (void)after.TryPushBack(next); // 예약했으므로 실패하지 않는다.
    }

    Array<GraphBoxItem> refitted(allocator_);
    if (auto fitted = RefitGraphComments(before.View(), after.View(), comments.View(), refitted);
        !fitted) {
        return ArrangeFailure(fitted.Error());
    }

    return ApplyArranged(moved.View(), {}, refitted.View(), Text(GraphAutoArrangeText), action);
}

bool GraphCanvas::SelectConnectedNodes(nodegraph::PinDirection direction) noexcept {
    if (model_.Get() == nullptr || selection_.IsEmpty()) {
        return false;
    }

    Array<Guid> found(allocator_);
    {
        auto read = model_->Read();
        if (!read) {
            Log::Warning(LogGraphView,
                         "A graph canvas could not read its model to select connected nodes "
                         "({Error})",
                         ErrorCodeName(read.Error()));
            return false;
        }

        const nodegraph::Graph* graph = read.Value().View().FindGraph(graph_);
        if (graph == nullptr) {
            return false;
        }

        Array<Guid> from(allocator_);
        if (auto collected = CollectSelectedInGraph(*graph, from); !collected) {
            Log::Warning(LogGraphView, "A graph canvas could not collect its selection ({Error})",
                         ErrorCodeName(collected.Error()));
            return false;
        }

        Array<Guid> beyond(allocator_);
        if (auto walked = nodegraph::CollectConnectedNodes(*graph, from.View(), direction, true,
                                                           allocator_, beyond);
            !walked) {
            Log::Warning(LogGraphView, "A graph canvas could not collect connected nodes ({Error})",
                         ErrorCodeName(walked.Error()));
            return false;
        }

        // 지금 선택 뒤에 새 노드를 만난 순서로 더한다.
        OrderedSet<Guid> chosen(allocator_);
        for (const Guid& id : selection_) {
            if (auto added = chosen.Add(Guid(id)); !added) {
                Log::Warning(LogGraphView, "A graph canvas could not merge its selection ({Error})",
                             ErrorCodeName(added.Error()));
                return false;
            }
        }

        const usize before = chosen.Count();
        for (const Guid& id : beyond) {
            if (auto added = chosen.Add(Guid(id)); !added) {
                Log::Warning(LogGraphView, "A graph canvas could not merge its selection ({Error})",
                             ErrorCodeName(added.Error()));
                return false;
            }
        }

        if (chosen.Count() == before) {
            return false;
        }

        if (auto reserved = found.TryReserve(chosen.Count()); !reserved) {
            Log::Warning(LogGraphView, "A graph canvas could not merge its selection ({Error})",
                         ErrorCodeName(reserved.Error()));
            return false;
        }

        for (const Guid& id : chosen) {
            (void)found.TryPushBack(Guid(id));
        }
    }

    SelectNodesKeepingComments(found.View());
    return true;
}

bool GraphCanvas::SelectDownstreamNodes() noexcept {
    return SelectConnectedNodes(nodegraph::PinDirection::Output);
}

bool GraphCanvas::SelectUpstreamNodes() noexcept {
    return SelectConnectedNodes(nodegraph::PinDirection::Input);
}

usize GraphCanvas::ArrangeItemCount() const noexcept {
    if (commentSelection_.IsEmpty() || model_.Get() == nullptr) {
        return PlacedSelectionCount();
    }

    auto read = model_->Read();
    if (!read) {
        return 0;
    }

    const nodegraph::Graph* graph = read.Value().View().FindGraph(graph_);
    if (graph == nullptr) {
        return 0;
    }

    Array<GraphBoxItem> nodeBoxes(allocator_);
    Array<GraphBoxItem> commentBoxes(allocator_);
    GraphArrangeGroups groups(allocator_);
    if (auto grouped = CollectArrangeGroups(read.Value(), *graph, nodeBoxes, commentBoxes, groups);
        !grouped) {
        return 0;
    }

    return groups.nodes.Size() + groups.comments.Size();
}

bool GraphCanvas::CanAlignSelection() const noexcept {
    return EditIdle() && ArrangeItemCount() >= ArrangeAlignMinimum;
}

bool GraphCanvas::CanDistributeSelection() const noexcept {
    return EditIdle() && ArrangeItemCount() >= ArrangeDistributeMinimum;
}

bool GraphCanvas::CanStackSelection() const noexcept {
    return EditIdle() && ArrangeItemCount() >= ArrangeStackMinimum;
}

bool GraphCanvas::HasStraightenTarget() const noexcept {
    auto read = model_->Read();
    if (!read) {
        return false;
    }

    const nodegraph::Graph* graph = read.Value().View().FindGraph(graph_);
    if (graph == nullptr) {
        return false;
    }

    for (const nodegraph::GraphEdge& edge : graph->edges) {
        if (selection_.Contains(edge.fromNode) && selection_.Contains(edge.toNode) &&
            !(edge.fromNode == edge.toNode) && !IsLinkNode(edge.fromNode) &&
            !IsLinkNode(edge.toNode)) {
            return true;
        }
    }

    return static_cast<bool>(HoveredStraightenEdge(read.Value(), *graph));
}

bool GraphCanvas::CanStraightenConnections() const noexcept {
    return EditIdle() && HasStraightenTarget();
}

bool GraphCanvas::CanAutoArrange() const noexcept {
    if (!EditIdle()) {
        return false;
    }

    if (PlacedSelectionCount() >= ArrangeAutoMinimum) {
        return true;
    }

    if (commentSelection_.IsEmpty() && !selection_.IsEmpty()) {
        return false;
    }

    auto read = model_->Read();
    if (!read) {
        return false;
    }

    const nodegraph::Graph* graph = read.Value().View().FindGraph(graph_);
    if (graph == nullptr || commentSelection_.IsEmpty()) {
        return graph != nullptr && !graph->nodes.IsEmpty();
    }

    // 고른 주석은 안의 노드를 정리한다.
    Array<Guid> inside(allocator_);
    return static_cast<bool>(CollectAutoArrangeNodes(read.Value(), *graph, inside)) &&
           inside.Size() >= ArrangeAutoMinimum;
}

bool GraphCanvas::CanSelectConnectedNodes() const noexcept {
    return model_.Get() != nullptr && !selection_.IsEmpty();
}

Result<void> GraphCanvas::MapArrangeCommands(const ui::CommandSet& graphEditor,
                                             ui::CommandList& list) noexcept {
    GraphCanvas* self = this;
    struct Binding {
        Guid id;
        Delegate<void()> execute;
        Delegate<bool()> canExecute;
    };

    const auto align = [self](nodegraph::GraphAlignment alignment) noexcept {
        return Binding{Guid{}, Delegate<void()>::CreateLambda([self, alignment]() noexcept {
                           ArrangeLogResult("align nodes", self->AlignSelection(alignment));
                       }),
                       Delegate<bool()>::CreateLambda(
                           [self]() noexcept { return self->CanAlignSelection(); })};
    };
    const auto distribute = [self](nodegraph::GraphAxis axis) noexcept {
        return Binding{Guid{}, Delegate<void()>::CreateLambda([self, axis]() noexcept {
                           ArrangeLogResult("distribute nodes", self->DistributeSelection(axis));
                       }),
                       Delegate<bool()>::CreateLambda(
                           [self]() noexcept { return self->CanDistributeSelection(); })};
    };
    const auto stack = [self](nodegraph::GraphAxis axis) noexcept {
        return Binding{Guid{}, Delegate<void()>::CreateLambda([self, axis]() noexcept {
                           ArrangeLogResult("stack nodes", self->StackSelection(axis));
                       }),
                       Delegate<bool()>::CreateLambda(
                           [self]() noexcept { return self->CanStackSelection(); })};
    };

    Binding bindings[] = {
        align(nodegraph::GraphAlignment::Top),
        align(nodegraph::GraphAlignment::Middle),
        align(nodegraph::GraphAlignment::Bottom),
        align(nodegraph::GraphAlignment::Left),
        align(nodegraph::GraphAlignment::Center),
        align(nodegraph::GraphAlignment::Right),
        Binding{Guid{}, Delegate<void()>::CreateLambda([self]() noexcept {
                    ArrangeLogResult("straighten connections", self->StraightenConnections());
                }),
                Delegate<bool()>::CreateLambda(
                    [self]() noexcept { return self->CanStraightenConnections(); })},
        distribute(nodegraph::GraphAxis::Horizontal),
        distribute(nodegraph::GraphAxis::Vertical),
        stack(nodegraph::GraphAxis::Horizontal),
        stack(nodegraph::GraphAxis::Vertical),
        Binding{Guid{}, Delegate<void()>::CreateLambda([self]() noexcept {
                    (void)self->SelectDownstreamNodes();
                }),
                Delegate<bool()>::CreateLambda(
                    [self]() noexcept { return self->CanSelectConnectedNodes(); })},
        Binding{Guid{}, Delegate<void()>::CreateLambda([self]() noexcept {
                    (void)self->SelectUpstreamNodes();
                }),
                Delegate<bool()>::CreateLambda(
                    [self]() noexcept { return self->CanSelectConnectedNodes(); })},
        Binding{
            Guid{}, Delegate<void()>::CreateLambda([self]() noexcept {
                ArrangeLogResult("auto arrange nodes", self->AutoArrange());
            }),
            Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanAutoArrange(); })},
    };
    static_assert(sizeof(bindings) / sizeof(bindings[0]) ==
                  sizeof(GraphArrangeCommandRows) / sizeof(GraphArrangeCommandRows[0]));

    // 표 순서가 명령 id 순서다(GraphEditorCommandText.h).
    for (usize i = 0; i < sizeof(bindings) / sizeof(bindings[0]); ++i) {
        const Guid id = GraphArrangeCommandRows[i].id;
        if (graphEditor.Find(id) == nullptr) {
            Log::Warning(LogGraphView,
                         "A graph canvas found no graph editor command {Command} to map", id);
            continue;
        }

        if (auto mapped = list.Map(id, {.execute = Move(bindings[i].execute),
                                        .canExecute = Move(bindings[i].canExecute)});
            !mapped) {
            return mapped;
        }
    }

    return Result<void>::Success();
}

void GraphCanvas::AddSelectConnectedEntries(ui::MenuBuilder& menu) noexcept {
    const auto shortcut = [this](Guid id) noexcept {
        return graphEditorCommands_.Get() != nullptr ? CommandShortcut(*graphEditorCommands_, id)
                                                     : ui::KeyChord{};
    };
    menu.AddEntry(Text(GraphSelectDownstreamText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [this]() noexcept { (void)SelectDownstreamNodes(); })},
                  shortcut(GraphSelectDownstreamCommand));
    menu.AddEntry(Text(GraphSelectUpstreamText),
                  {.execute = Delegate<void()>::CreateLambda(
                       [this]() noexcept { (void)SelectUpstreamNodes(); })},
                  shortcut(GraphSelectUpstreamCommand));
}

void GraphCanvas::AddArrangeEntries(ui::MenuBuilder& menu) noexcept {
    if (IsReadOnly()) {
        return;
    }

    menu.AddSubMenu(
        Text(ArrangeAlignmentMenu),
        ui::MenuFill::CreateLambda([this](ui::MenuBuilder& sub) noexcept {
            const auto shortcut = [this](Guid id) noexcept {
                return graphEditorCommands_.Get() != nullptr
                           ? CommandShortcut(*graphEditorCommands_, id)
                           : ui::KeyChord{};
            };
            // 메뉴를 연 노드나 주석이 정렬 기준이다(UE GetGraphNodeForMenu — 단축키에는 없다).
            const Guid cardinal =
                contextKind_ == GraphContextMenuKind::Comment ? contextComment_ : contextNode_;
            struct AlignEntry {
                Guid id;
                nodegraph::GraphAlignment alignment;
            };

            const AlignEntry aligns[] = {
                {GraphAlignTopCommand, nodegraph::GraphAlignment::Top},
                {GraphAlignMiddleCommand, nodegraph::GraphAlignment::Middle},
                {GraphAlignBottomCommand, nodegraph::GraphAlignment::Bottom},
                {GraphAlignLeftCommand, nodegraph::GraphAlignment::Left},
                {GraphAlignCenterCommand, nodegraph::GraphAlignment::Center},
                {GraphAlignRightCommand, nodegraph::GraphAlignment::Right},
            };
            sub.BeginSection(Text(ArrangeAlignHeading));
            for (const AlignEntry& entry : aligns) {
                const nodegraph::GraphAlignment alignment = entry.alignment;
                sub.AddEntry(
                    Text(ArrangeAlignTitle(alignment)),
                    {.execute =
                         Delegate<void()>::CreateLambda([this, alignment, cardinal]() noexcept {
                             ArrangeLogResult("align nodes", AlignSelection(alignment, cardinal));
                         }),
                     .canExecute = Delegate<bool()>::CreateLambda(
                         [this]() noexcept { return CanAlignSelection(); })},
                    shortcut(entry.id));
            }

            sub.AddEntry(Text(GraphStraightenText),
                         {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                              ArrangeLogResult("straighten connections", StraightenConnections());
                          }),
                          .canExecute = Delegate<bool()>::CreateLambda(
                              [this]() noexcept { return CanStraightenConnections(); })},
                         shortcut(GraphStraightenCommand));
            sub.BeginSection(Text(ArrangeDistributionHeading));
            for (const nodegraph::GraphAxis axis :
                 {nodegraph::GraphAxis::Horizontal, nodegraph::GraphAxis::Vertical}) {
                const bool horizontal = axis == nodegraph::GraphAxis::Horizontal;
                sub.AddEntry(Text(horizontal ? GraphDistributeHorizontallyText
                                             : GraphDistributeVerticallyText),
                             {.execute = Delegate<void()>::CreateLambda([this, axis]() noexcept {
                                  ArrangeLogResult("distribute nodes", DistributeSelection(axis));
                              }),
                              .canExecute = Delegate<bool()>::CreateLambda(
                                  [this]() noexcept { return CanDistributeSelection(); })},
                             shortcut(horizontal ? GraphDistributeHorizontallyCommand
                                                 : GraphDistributeVerticallyCommand));
            }

            sub.BeginSection(Text(ArrangeStackHeading));
            for (const nodegraph::GraphAxis axis :
                 {nodegraph::GraphAxis::Horizontal, nodegraph::GraphAxis::Vertical}) {
                const bool horizontal = axis == nodegraph::GraphAxis::Horizontal;
                sub.AddEntry(
                    Text(horizontal ? GraphStackHorizontallyText : GraphStackVerticallyText),
                    {.execute = Delegate<void()>::CreateLambda([this, axis]() noexcept {
                         ArrangeLogResult("stack nodes", StackSelection(axis));
                     }),
                     .canExecute = Delegate<bool()>::CreateLambda(
                         [this]() noexcept { return CanStackSelection(); })},
                    shortcut(horizontal ? GraphStackHorizontallyCommand
                                        : GraphStackVerticallyCommand));
            }

            return Result<void>::Success();
        }));
    menu.AddEntry(Text(GraphAutoArrangeText),
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                       ArrangeLogResult("auto arrange nodes", AutoArrange());
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return CanAutoArrange(); })},
                  graphEditorCommands_.Get() != nullptr
                      ? CommandShortcut(*graphEditorCommands_, GraphAutoArrangeCommand)
                      : ui::KeyChord{});
}

void GraphCanvas::AddStraightenPinEntries(ui::MenuBuilder& menu) noexcept {
    // 숨은 핀의 선은 그리지 않으므로 펼 것이 없다.
    const auto drawn = [this](const nodegraph::GraphEdge& edge) noexcept {
        return !IsLinkNode(edge.fromNode) && !IsLinkNode(edge.toNode) &&
               PinEndpoint({edge.fromNode, edge.fromPin, nodegraph::PinDirection::Output}) &&
               PinEndpoint({edge.toNode, edge.toPin, nodegraph::PinDirection::Input});
    };
    bool any = false;
    for (const nodegraph::GraphEdge& edge : contextLinks_) {
        any = any || drawn(edge);
    }

    if (!any || !EditIdle()) {
        return;
    }

    menu.AddSubMenu(
        Text(ArrangeStraightenMenu),
        ui::MenuFill::CreateLambda([this, drawn](ui::MenuBuilder& sub) noexcept {
            sub.AddEntry(Text(ArrangeStraightenAll),
                         {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                              ArrangeLogResult("straighten pin connections",
                                               StraightenPinConnections(contextPin_));
                          })});
            for (usize index = 0; index < contextLinks_.Size(); ++index) {
                if (!drawn(contextLinks_[index])) {
                    continue;
                }

                sub.AddEntry(contextStraightenLabels_[index],
                             {.execute = Delegate<void()>::CreateLambda([this, index]() noexcept {
                                  ArrangeLogResult(
                                      "straighten pin connections",
                                      StraightenPinConnections(contextPin_, contextLinks_[index]));
                              })});
            }

            return Result<void>::Success();
        }));
}

} // namespace rocks::editor
