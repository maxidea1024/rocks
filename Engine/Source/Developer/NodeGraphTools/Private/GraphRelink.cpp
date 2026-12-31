#include <Core/Containers/Array.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphLinkEnds.h>
#include <NodeGraphTools/GraphRelink.h>

namespace rocks::nodegraph {

namespace graph_relink {

// 옮길 간선 하나다.
struct MovedEdge {
    GraphEdge old;
    GraphEdge next;
    // 새 간선이 옛 간선을 바꾸지 않아 먼저 끊는다.
    bool needsDisconnect = false;
};

// 판정과 명령이 함께 쓰는 계획이다.
class RelinkPlan {
public:
    RelinkPlan(const GraphReadView& view, const GraphRelink& relink, Allocator& scratch) noexcept
        : view_(view), relink_(relink), scratch_(scratch), edges_(scratch) {
    }

    Span<const MovedEdge> Edges() const noexcept {
        return edges_.View();
    }

    Result<GraphRelinkCheck> Build() noexcept {
        graph_ = view_.FindGraph(relink_.graph);
        if (graph_ == nullptr) {
            return Refuse(GraphRelinkIssue::NotArrow);
        }

        return relink_.links.IsEmpty() ? BuildEdge() : BuildLinks();
    }

private:
    using Checked = Result<GraphRelinkCheck>;

    Checked Refuse(GraphRelinkIssue issue) noexcept {
        check_.issue = issue;
        return Checked::Success(check_);
    }

    GraphEdge MoveEnd(GraphEdge edge) const noexcept {
        (relink_.movesTarget ? edge.toNode : edge.fromNode) = relink_.newEnd.node;
        (relink_.movesTarget ? edge.toPin : edge.fromPin) = relink_.newEnd.pin;
        edge.order = 0;
        return edge;
    }

    // 연결 노드가 없는 화살표다.
    Checked BuildEdge() noexcept {
        bool isFound = false;
        for (const GraphEdge& edge : view_.EdgesInto(*graph_, relink_.edge.toNode)) {
            isFound = isFound || SameEnds(edge, relink_.edge);
        }

        if (!isFound) {
            return Refuse(GraphRelinkIssue::NotArrow);
        }

        const Guid current = relink_.movesTarget ? relink_.edge.toNode : relink_.edge.fromNode;
        if (relink_.newEnd.node == current) {
            return Refuse(GraphRelinkIssue::SameEnd);
        }

        const GraphEdge next = MoveEnd(relink_.edge);
        auto connection = Check(next);
        if (!connection) {
            return Checked::Failure(connection.Error());
        }

        check_.connection = connection.Value();
        if (!check_.connection.Allowed() ||
            check_.connection.verdict.action == ConnectAction::MakeWithConversion) {
            return Refuse(GraphRelinkIssue::Denied);
        }

        return AddMoved(relink_.edge, next, check_.connection, 1);
    }

    Checked BuildLinks() noexcept {
        Array<GraphLinkEnds> ends(scratch_);
        for (const Guid& link : relink_.links) {
            GraphLinkEnds found;
            auto isLink = FindGraphLinkEnds(view_, relink_.graph, link, scratch_, found);
            if (!isLink) {
                return Checked::Failure(isLink.Error());
            }

            if (!isLink.Value() ||
                (!ends.IsEmpty() && !(ends[0].source.fromNode == found.source.fromNode &&
                                      ends[0].target.toNode == found.target.toNode))) {
                return Refuse(GraphRelinkIssue::NotArrow);
            }

            if (auto added = ends.TryPushBack(found); !added) {
                return Checked::Failure(added.Error());
            }
        }

        const Guid current = relink_.movesTarget ? ends[0].target.toNode : ends[0].source.fromNode;
        if (relink_.newEnd.node == current) {
            return Refuse(GraphRelinkIssue::SameEnd);
        }

        for (usize index = 0; index < ends.Size(); ++index) {
            auto isAccepted = CheckArrow(ends[index], relink_.links[index]);
            if (!isAccepted) {
                return Checked::Failure(isAccepted.Error());
            }

            if (!isAccepted.Value()) {
                return Refuse(GraphRelinkIssue::Denied);
            }
        }

        for (const GraphLinkEnds& each : ends) {
            const GraphEdge& old = relink_.movesTarget ? each.target : each.source;
            const GraphEdge next = MoveEnd(old);
            auto connection = Check(next);
            if (!connection) {
                return Checked::Failure(connection.Error());
            }

            if (!connection.Value().Allowed() ||
                connection.Value().verdict.action == ConnectAction::MakeWithConversion) {
                return Refuse(GraphRelinkIssue::Denied);
            }

            auto moved = AddMoved(old, next, connection.Value(), ends.Size());
            if (!moved || !moved.Value().Allowed()) {
                return moved;
            }
        }

        return Checked::Success(check_);
    }

    // 새 출발에서 새 도착으로 새로 이을 때 schema가 link와 같은 종류를 사이에 넣는지다. 노드를
    // 만들지 않으므로 그래프의 상한을 보는 CheckConnection은 쓰지 않는다.
    Result<bool> CheckArrow(const GraphLinkEnds& ends, Guid link) noexcept {
        const PinRef from = relink_.movesTarget ? PinRef{ends.source.fromNode, ends.source.fromPin}
                                                : relink_.newEnd;
        const PinRef to =
            relink_.movesTarget ? relink_.newEnd : PinRef{ends.target.toNode, ends.target.toPin};
        ConnectCheck& connection = check_.connection;
        connection = ConnectCheck{};
        connection.edge.fromNode = from.node;
        connection.edge.fromPin = from.pin;
        connection.edge.toNode = to.node;
        connection.edge.toPin = to.pin;
        connection.sameNode = from.node == to.node;
        PinList fromPins(scratch_);
        PinList toPins(scratch_);
        auto fromPin = FindPin(from, PinDirection::Output, fromPins);
        auto toPin = FindPin(to, PinDirection::Input, toPins);
        if (!fromPin || !toPin) {
            return Result<bool>::Failure(!fromPin ? fromPin.Error() : toPin.Error());
        }

        if (fromPin.Value() == nullptr || toPin.Value() == nullptr) {
            connection.block = ConnectBlock::MissingEnd;
            return Result<bool>::Success(false);
        }

        connection.defaultCompatible = DefaultPinsCompatible(*fromPin.Value(), *toPin.Value());
        auto outgoing = CountOutgoing(from);
        if (!outgoing) {
            return Result<bool>::Failure(outgoing.Error());
        }

        ConnectQuery query;
        query.graph = graph_;
        query.from = from;
        query.to = to;
        query.fromPin = fromPin.Value();
        query.toPin = toPin.Value();
        query.fromEdgeCount = outgoing.Value();
        query.toEdgeCount = CountIncoming(to);
        const GraphSchema* schema = view_.Registry().FindSchema(view_.Document().domain);
        if (schema != nullptr) {
            connection.verdict = schema->CanConnect(view_, query);
        }

        // 모르는 종류를 넣는 판정이면 옮긴 화살표가 새로 그은 것과 달라진다.
        const GraphNode* node = view_.FindNode(*graph_, link);
        return Result<bool>::Success(connection.verdict.action ==
                                         ConnectAction::MakeWithConversion &&
                                     connection.verdict.conversionNodeType == node->type);
    }

    // old를 next로 옮기는 것을 계획에 더한다. count는 함께 옮기는 간선의 수다. 새 끝의 핀을 함께
    // 쓰므로 서로 끊지 않아야 한다.
    Checked AddMoved(const GraphEdge& old, const GraphEdge& next, const ConnectCheck& connection,
                     usize count) noexcept {
        const ConnectAction action = connection.verdict.action;
        const bool replacesBoth = action == ConnectAction::MakeReplacingBoth;
        const bool replacesInput = replacesBoth || action == ConnectAction::MakeReplacingInput;
        const bool replacesOutput = replacesBoth || action == ConnectAction::MakeReplacingOutput;
        auto outgoing = CountOutgoing(PinRef{next.fromNode, next.fromPin});
        if (!outgoing) {
            return Checked::Failure(outgoing.Error());
        }

        const uint32 incoming = CountIncoming(PinRef{next.toNode, next.toPin});
        // 그대로인 쪽의 핀에는 옛 간선이 있다. 새 끝의 핀에는 옮기는 것이 없다.
        const uint32 kept = relink_.movesTarget ? outgoing.Value() : incoming;
        const uint32 shared = relink_.movesTarget ? incoming : outgoing.Value();
        const bool replacesKept = relink_.movesTarget ? replacesOutput : replacesInput;
        const bool replacesShared = relink_.movesTarget ? replacesInput : replacesOutput;
        if ((replacesKept && kept != 1) || (replacesShared && (shared != 0 || count != 1))) {
            return Refuse(GraphRelinkIssue::BreaksOthers);
        }

        if (relink_.movesTarget && !replacesInput) {
            PinList pins(scratch_);
            auto pin = FindPin(PinRef{next.toNode, next.toPin}, PinDirection::Input, pins);
            if (!pin) {
                return Checked::Failure(pin.Error());
            }

            if (pin.Value() != nullptr && pin.Value()->maxEdges != UnlimitedEdges &&
                shared + count > pin.Value()->maxEdges) {
                return Refuse(GraphRelinkIssue::BreaksOthers);
            }
        }

        auto added = edges_.TryPushBack(
            MovedEdge{.old = old, .next = next, .needsDisconnect = !replacesKept});
        return added ? Checked::Success(check_) : Checked::Failure(added.Error());
    }

    Result<ConnectCheck> Check(const GraphEdge& edge) noexcept {
        return CheckConnection(
            view_, relink_.graph,
            ConnectEnd{PinRef{edge.fromNode, edge.fromPin}, PinDirection::Output},
            ConnectEnd{PinRef{edge.toNode, edge.toPin}, PinDirection::Input}, scratch_);
    }

    // end의 핀이다. 노드나 핀이 없거나 핀을 모르는 노드면 nullptr이다. pins가 핀을 갖는다.
    Result<const PinDescriptor*> FindPin(const PinRef& end, PinDirection direction,
                                         PinList& pins) noexcept {
        using Found = Result<const PinDescriptor*>;
        const GraphNode* node = view_.FindNode(*graph_, end.node);
        if (node == nullptr) {
            return Found::Success(nullptr);
        }

        if (auto collected = view_.CollectPins(*graph_, *node, pins); !collected) {
            return collected.Error() == ErrorCode::NotFound ? Found::Success(nullptr)
                                                            : Found::Failure(collected.Error());
        }

        for (const PinDescriptor& pin : pins.View()) {
            if (pin.direction == direction && pin.key == end.pin) {
                return Found::Success(&pin);
            }
        }

        return Found::Success(nullptr);
    }

    Result<uint32> CountOutgoing(const PinRef& end) noexcept {
        Array<GraphEdge> outgoing(scratch_);
        auto collected = view_.CollectEdgesFrom(*graph_, end.node, end.pin, outgoing);
        return collected ? Result<uint32>::Success(static_cast<uint32>(outgoing.Size()))
                         : Result<uint32>::Failure(collected.Error());
    }

    uint32 CountIncoming(const PinRef& end) const noexcept {
        uint32 count = 0;
        for (const GraphEdge& edge : view_.EdgesInto(*graph_, end.node)) {
            count += edge.toPin == end.pin ? 1u : 0u;
        }

        return count;
    }

    static bool SameEnds(const GraphEdge& left, const GraphEdge& right) noexcept {
        return left.fromNode == right.fromNode && left.fromPin == right.fromPin &&
               left.toNode == right.toNode && left.toPin == right.toPin;
    }

    const GraphReadView& view_;
    const GraphRelink& relink_;
    Allocator& scratch_;
    const Graph* graph_ = nullptr;
    GraphRelinkCheck check_;
    Array<MovedEdge> edges_;
};

} // namespace graph_relink

Result<GraphRelinkCheck> CheckGraphRelink(const GraphReadView& view, const GraphRelink& relink,
                                          Allocator& scratch) noexcept {
    return graph_relink::RelinkPlan(view, relink, scratch).Build();
}

Result<void> AppendGraphRelink(const GraphReadView& view, const GraphRelink& relink,
                               Allocator& scratch, GraphCommandList& out) noexcept {
    graph_relink::RelinkPlan plan(view, relink, scratch);
    auto check = plan.Build();
    if (!check) {
        return Result<void>::Failure(check.Error());
    }

    if (!check.Value().Allowed()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const graph_relink::MovedEdge& edge : plan.Edges()) {
        if (edge.needsDisconnect) {
            if (auto removed = out.Disconnect(relink.graph, edge.old); !removed) {
                return removed;
            }
        }

        if (auto connected = out.Connect(relink.graph, edge.next); !connected) {
            return connected;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::nodegraph
