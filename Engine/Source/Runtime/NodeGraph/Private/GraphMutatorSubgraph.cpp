#include "GraphMutatorCore.h"
#include "GraphOwnerTable.h"

#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/GraphOwnership.h>

// 하위 그래프 인터페이스·경계 노드 명령 규칙과 주인 노드 규칙이다(Docs/Design/NodeGraph 10.1절
// NG3c·10.2절 NG3d).

namespace rocks::nodegraph::detail {

namespace {

bool SubgraphIsZero(const Guid& id) noexcept {
    return id.high == 0 && id.low == 0;
}

bool SubgraphNameNone(Name name) noexcept {
    return !name.IsValid() || name.IsNone();
}

void SubgraphSwap(Array<GraphBoundaryPin>& left, Array<GraphBoundaryPin>& right) noexcept {
    Array<GraphBoundaryPin> temporary(Move(left));
    left = Move(right);
    right = Move(temporary);
}

} // namespace

Guid GraphMutatorCore::OwnedGraph(Guid collapsedNode) const noexcept {
    for (const Graph& graph : document_.graphs) {
        if (graph.role == GraphRole::Collapsed && graph.ownerNode == collapsedNode) {
            return graph.id;
        }
    }

    return Guid{};
}

Result<void> GraphMutatorCore::CollectOwnedGraphs(Guid node, Array<Guid>& out) const noexcept {
    out.Clear();
    for (const Graph& graph : document_.graphs) {
        if (graph.ownerNode == node) {
            if (auto pushed = out.TryPushBack(graph.id); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Guid GraphMutatorCore::ParentGraph(const Graph& graph) const noexcept {
    if (SubgraphIsZero(graph.ownerNode)) {
        return Guid{};
    }

    for (const Graph& candidate : document_.graphs) {
        if (NodeIndex(candidate, graph.ownerNode) != IndexNone) {
            return candidate.id;
        }
    }

    return Guid{};
}

bool GraphMutatorCore::InsideOwned(Guid graph, Guid node) const noexcept {
    // graph에서 부모를 따라 올라가며 node가 주인인 그래프를 만나는지 본다. 깊이는 그래프 수를 넘지
    // 않는다.
    Guid current = graph;
    for (usize step = 0; step <= document_.graphs.Size(); ++step) {
        const usize index = GraphIndex(current);
        if (index == IndexNone) {
            return false;
        }

        const Graph& at = document_.graphs[index];
        if (at.ownerNode == node) {
            return true;
        }

        current = ParentGraph(at);
        if (SubgraphIsZero(current)) {
            return false;
        }
    }

    return false;
}

bool GraphMutatorCore::MayOwnGraphs(const GraphNode& node) const noexcept {
    if (registry_.IsCollapsed(node.type)) {
        return true;
    }

    const RegisteredNodeType* registered =
        SubgraphNameNone(node.type) ? nullptr : registry_.FindNodeType(document_.domain, node.type);
    // 등록되지 않은 종류와 migration 전 노드는 지금 서술에 없는 역할의 그래프도
    // 갖는다(CanOwnGraph와 같다).
    return registered == nullptr ||
           node.typeSchemaVersion != registered->descriptor.schemaVersion ||
           !registered->descriptor.ownedGraphs.IsEmpty();
}

Result<void> GraphMutatorCore::RecordPlaced(Guid graph, Guid node) noexcept {
    return placed_.TryPushBack(PlacedNode{graph, node, commandIndex_});
}

Result<void> GraphMutatorCore::CheckPlacedNodes() noexcept {
    const GraphSchema* schema = registry_.FindSchema(document_.domain);
    if (schema == nullptr) {
        return Result<void>::Success();
    }

    // 접힌 노드를 놓으면 그 안의 노드도 같은 context로 본다(도메인 그래프에서는 멈춘다).
    Array<Guid> folded(allocator_);
    Guid lastGraph;
    const Graph* context = nullptr;
    const auto allowed = [this, schema, &context](const GraphNode& node) noexcept {
        const RegisteredNodeType* type = registry_.FindNodeType(document_.domain, node.type);
        return type == nullptr || registry_.IsBoundary(node.type) ||
               schema->CanPlaceNode(*context, type->descriptor);
    };

    for (const PlacedNode& placed : placed_) {
        const Graph* graph = FindGraph(placed.graph);
        const usize index = graph != nullptr ? NodeIndex(*graph, placed.node) : IndexNone;
        if (index == IndexNone) {
            // 뒤 명령이 지웠거나 옮겼다(옮긴 자리는 따로 적혀 있다).
            continue;
        }

        if (!(lastGraph == placed.graph)) {
            lastGraph = placed.graph;
            context = FindContextGraph(document_, *graph);
        }

        if (context == nullptr) {
            continue;
        }

        commandIndex_ = placed.command;
        const GraphNode& node = graph->nodes[index];
        if (!allowed(node)) {
            return Fail(GraphCommandReason::NodeNotAllowed, placed.graph, placed.node);
        }

        folded.Clear();
        if (registry_.IsCollapsed(node.type)) {
            if (auto pushed = folded.TryPushBack(OwnedGraph(node.id)); !pushed) {
                return pushed;
            }
        }

        for (usize next = 0; next < folded.Size(); ++next) {
            const Graph* inner = FindGraph(folded[next]);
            if (inner == nullptr) {
                continue;
            }

            for (const GraphNode& child : inner->nodes) {
                if (!allowed(child)) {
                    return Fail(GraphCommandReason::NodeNotAllowed, inner->id, child.id);
                }

                if (registry_.IsCollapsed(child.type)) {
                    if (auto pushed = folded.TryPushBack(OwnedGraph(child.id)); !pushed) {
                        return pushed;
                    }
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> GraphMutatorCore::AddNodesLosingEnds(const Graph& graph, Array<Guid>& nodes) noexcept {
    // 지울 노드의 id 순 목록이다(들어 있는지 볼 때 쓴다).
    Array<Guid> removed(allocator_);
    const auto position = [&removed](const Guid& id) noexcept {
        usize low = 0;
        usize high = removed.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (CompareGuid(removed[middle], id) < 0) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        return low;
    };

    const auto contains = [&removed, &position](const Guid& id) noexcept {
        const usize at = position(id);
        return at < removed.Size() && removed[at] == id;
    };

    if (auto copied = removed.TryAppend(nodes.View()); !copied) {
        return copied;
    }

    algo::Sort(removed.View(), [](const Guid& left, const Guid& right) noexcept {
        return CompareGuid(left, right) < 0;
    });

    Array<Guid> neighbors(allocator_);
    Array<GraphEdge> edges(allocator_);
    // 더한 노드도 이웃을 다시 본다(목록이 늘지 않을 때 끝난다).
    for (usize next = 0; next < nodes.Size(); ++next) {
        const Guid id = nodes[next];
        neighbors.Clear();
        edges.Clear();
        if (auto collected = CollectIncoming(graph, id, Name(), edges); !collected) {
            return collected;
        }

        for (const GraphEdge& edge : edges) {
            if (auto pushed = neighbors.TryPushBack(edge.fromNode); !pushed) {
                return pushed;
            }
        }

        edges.Clear();
        if (auto collected = CollectOutgoing(graph, id, Name(), edges); !collected) {
            return collected;
        }

        for (const GraphEdge& edge : edges) {
            if (auto pushed = neighbors.TryPushBack(edge.toNode); !pushed) {
                return pushed;
            }
        }

        for (const Guid& neighbor : neighbors) {
            const usize index = NodeIndex(graph, neighbor);
            if (index == IndexNone || contains(neighbor)) {
                continue;
            }

            const RegisteredNodeType* type =
                registry_.FindNodeType(document_.domain, graph.nodes[index].type);
            if (type == nullptr ||
                !HasCapability(type->descriptor.capabilities, NodeCapabilities::RequiresBothEnds)) {
                continue;
            }

            // 이번에 간선이 모두 없어지는 쪽이 있을 때만 지운다. 처음부터 비어 있던 쪽은 세지
            // 않는다.
            bool incoming = false;
            bool outgoing = false;
            edges.Clear();
            if (auto collected = CollectIncoming(graph, neighbor, Name(), edges); !collected) {
                return collected;
            }

            const bool hadIncoming = !edges.IsEmpty();
            for (const GraphEdge& edge : edges) {
                incoming = incoming || !contains(edge.fromNode);
            }

            edges.Clear();
            if (auto collected = CollectOutgoing(graph, neighbor, Name(), edges); !collected) {
                return collected;
            }

            const bool hadOutgoing = !edges.IsEmpty();
            for (const GraphEdge& edge : edges) {
                outgoing = outgoing || !contains(edge.toNode);
            }

            if (incoming == hadIncoming && outgoing == hadOutgoing) {
                continue;
            }

            if (auto pushed = nodes.TryPushBack(neighbor); !pushed) {
                return pushed;
            }

            if (auto inserted = removed.TryInsert(neighbor, position(neighbor)); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }
    }

    return Result<void>::Success();
}

Result<void> GraphMutatorCore::CheckPlacement(Guid graph, const GraphNode& node) noexcept {
    const Graph* target = FindGraph(graph);
    if (target == nullptr) {
        return Result<void>::Success();
    }

    if (registry_.IsBoundary(node.type)) {
        boundaryTouched_ = true;
        if (target->role != GraphRole::Collapsed) {
            return Fail(GraphCommandReason::BoundaryNode, graph, node.id);
        }
    }

    if (registry_.IsCollapsed(node.type)) {
        boundaryTouched_ = true;
        if (SubgraphIsZero(OwnedGraph(node.id))) {
            return Fail(GraphCommandReason::BoundaryNode, graph, node.id);
        }
    }

    // 자기가 가진 그래프 나무 안에 둘 수 없다(GI16·GI17 순환). 도메인 그래프는 노드보다 먼저 더했을
    // 수 있다.
    if (MayOwnGraphs(node) && InsideOwned(graph, node.id)) {
        return Fail(GraphCommandReason::OwnerCycle, graph, node.id);
    }

    return Result<void>::Success();
}

Result<void> GraphMutatorCore::SetGraphBoundary(const GraphCommand& command) noexcept {
    Graph* graph = FindGraph(command.graph);
    if (graph == nullptr) {
        return Fail(GraphCommandReason::GraphMissing, command.graph);
    }

    if (graph->role != GraphRole::Collapsed) {
        return Fail(GraphCommandReason::GraphRole, command.graph);
    }

    // GI15 경계 목록 규칙.
    const usize total = command.inputs.Size() + command.outputs.Size();
    if (total > MaxPinsPerNode) {
        return Fail(GraphCommandReason::BoundaryInvalid, command.graph);
    }

    const auto at = [&command](usize position) noexcept -> const GraphBoundaryPin& {
        return position < command.inputs.Size() ? command.inputs[position]
                                                : command.outputs[position - command.inputs.Size()];
    };

    for (usize position = 0; position < total; ++position) {
        if (!IsValidBoundaryPin(command.inputs.View(), command.outputs.View(), position)) {
            return Fail(GraphCommandReason::BoundaryInvalid, command.graph, Guid{},
                        at(position).key);
        }
    }

    boundaryTouched_ = true;
    // 핀이 바뀌는 노드: 이 그래프의 경계 노드와 부모의 Graph.Collapsed. 옛 핀 목록(고아 핀의 마지막
    // 타입)을 먼저 센다.
    struct Affected {
        explicit Affected(Allocator& allocator) noexcept : pins(allocator) {
        }

        Guid graph;
        Guid node;
        PinList pins;
        bool known = false;
    };

    Array<Affected> affected(allocator_);
    const auto addAffected = [this, &affected](const Graph& owner,
                                               const GraphNode& node) noexcept -> Result<void> {
        auto added = affected.TryEmplaceBack(allocator_);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        Affected& entry = *added.Value();
        entry.graph = owner.id;
        entry.node = node.id;
        auto known = PinsOf(owner, node, entry.pins);
        if (!known) {
            return Result<void>::Failure(known.Error());
        }

        entry.known = known.Value();
        return Result<void>::Success();
    };

    for (const GraphNode& node : graph->nodes) {
        if (registry_.IsBoundary(node.type)) {
            if (auto added = addAffected(*graph, node); !added) {
                return added;
            }
        }
    }

    const Guid parentId = ParentGraph(*graph);
    if (const Graph* parent = FindGraph(parentId); parent != nullptr) {
        const usize index = NodeIndex(*parent, graph->ownerNode);
        if (index != IndexNone) {
            if (auto added = addAffected(*parent, parent->nodes[index]); !added) {
                return added;
            }
        }
    }

    // 경계 목록은 그래프 머리 op 하나로 바꾼다(적용 때 GraphBoundaryChanged·NodePinsChanged 기록).
    GraphPatchOp op = MakeOp(GraphSlotKind::GraphBoundary, command.graph);
    op.hasValue = true;
    if (auto copied = op.graphValue.inputs.TryAppend(command.inputs.View()); !copied) {
        return copied;
    }

    if (auto copied = op.graphValue.outputs.TryAppend(command.outputs.View()); !copied) {
        return copied;
    }

    if (auto emitted = Emit(Move(op)); !emitted) {
        return emitted;
    }

    // 사라진 경계 핀에 닿은 간선·값은 고아 핀으로, 다시 생긴 키는 재결합한다(핀 재정리).
    for (const Affected& entry : affected) {
        Graph* owner = FindGraph(entry.graph);
        ROCKS_ASSERT(owner != nullptr);
        const usize index = NodeIndex(*owner, entry.node);
        ROCKS_ASSERT(index != IndexNone);
        GraphNode changed(allocator_);
        if (auto cloned = CloneGraphNode(owner->nodes[index], changed); !cloned) {
            return cloned;
        }

        if (auto reconciled = ReconcileNode(*owner, Move(changed), Span<const PinKeyRename>(),
                                            entry.known ? &entry.pins : nullptr, nullptr);
            !reconciled) {
            return reconciled;
        }
    }

    return Result<void>::Success();
}

Result<void> GraphMutatorCore::RemoveGraphTree(Guid graphId, bool keepUndeletable) noexcept {
    boundaryTouched_ = true;
    Graph* graph = FindGraph(graphId);
    if (graph == nullptr || FindLayoutGraph(graphId) == nullptr) {
        return Fail(GraphCommandReason::GraphMissing, graphId);
    }

    // 주인이 있는 도메인 그래프에는 지울 수 없는 노드가 늘 있다(상태 그래프의 출력). 그 그래프와 그
    // 아래에서는 삭제 불가를 보지 않는다(10.2절).
    const bool domainOwned =
        graph->role == GraphRole::DomainDefined && !SubgraphIsZero(graph->ownerNode);
    const bool keep = keepUndeletable && !domainOwned;
    if (keep) {
        // 경계 노드는 그래프와 함께만 지워지므로 뺀다(10.1절).
        for (const GraphNode& node : graph->nodes) {
            const RegisteredNodeType* type = registry_.FindNodeType(document_.domain, node.type);
            if (type != nullptr && !registry_.IsBoundary(node.type) &&
                !HasCapability(type->descriptor.capabilities, NodeCapabilities::CanDelete)) {
                return Fail(GraphCommandReason::CannotDelete, graphId, node.id);
            }
        }
    }

    Array<Guid> children(allocator_);
    for (const Graph& candidate : document_.graphs) {
        if (!SubgraphIsZero(candidate.ownerNode) &&
            NodeIndex(*graph, candidate.ownerNode) != IndexNone) {
            if (auto pushed = children.TryPushBack(candidate.id); !pushed) {
                return pushed;
            }
        }
    }

    // 안쪽 하위 그래프부터 지운다(그래프 배열이 줄어 graph 포인터는 다시 찾는다).
    for (const Guid& child : children) {
        if (auto removed = RemoveGraphTree(child, keep); !removed) {
            return removed;
        }
    }

    graph = FindGraph(graphId);
    ROCKS_ASSERT(graph != nullptr);

    // 내용을 먼저 뺀다: 간선 → 노드 배치·노드 → 주석 → 북마크 → 그래프.
    Array<GraphEdge> edges(allocator_);
    if (auto copied = edges.TryAppend(graph->edges.View()); !copied) {
        return copied;
    }

    for (const GraphEdge& edge : edges) {
        if (auto erased = EraseEdge(graphId, edge); !erased) {
            return erased;
        }
    }

    Array<Guid> nodes(allocator_);
    for (const GraphNode& node : FindGraph(graphId)->nodes) {
        if (auto pushed = nodes.TryPushBack(node.id); !pushed) {
            return pushed;
        }
    }

    for (const Guid& id : nodes) {
        GraphPatchOp nodeLayout = MakeOp(GraphSlotKind::NodeLayout, graphId);
        nodeLayout.id = id;
        if (auto emitted = Emit(Move(nodeLayout)); !emitted) {
            return emitted;
        }

        GraphPatchOp node = MakeOp(GraphSlotKind::Node, graphId);
        node.id = id;
        if (auto emitted = Emit(Move(node)); !emitted) {
            return emitted;
        }
    }

    Array<Guid> comments(allocator_);
    Array<uint32> bookmarks(allocator_);
    const GraphLayout* current = FindLayoutGraph(graphId);
    for (const CommentBox& comment : current->comments) {
        if (auto pushed = comments.TryPushBack(comment.id); !pushed) {
            return pushed;
        }
    }

    for (const Bookmark& bookmark : current->bookmarks) {
        if (auto pushed = bookmarks.TryPushBack(bookmark.number); !pushed) {
            return pushed;
        }
    }

    for (const Guid& id : comments) {
        GraphPatchOp op = MakeOp(GraphSlotKind::Comment, graphId);
        op.id = id;
        if (auto emitted = Emit(Move(op)); !emitted) {
            return emitted;
        }
    }

    for (const uint32 number : bookmarks) {
        GraphPatchOp op = MakeOp(GraphSlotKind::Bookmark, graphId);
        op.number = number;
        if (auto emitted = Emit(Move(op)); !emitted) {
            return emitted;
        }
    }

    GraphPatchOp op = MakeOp(GraphSlotKind::Graph, graphId);
    return Emit(Move(op));
}

Result<void> GraphMutatorCore::CheckSubgraphsAtEnd(usize lastCommand) noexcept {
    if (!boundaryTouched_) {
        return Result<void>::Success();
    }

    commandIndex_ = static_cast<uint32>(lastCommand);
    GraphOwnerTable owners(allocator_);
    if (auto built = owners.Build(document_); !built) {
        return built;
    }

    for (usize index = 0; index < document_.graphs.Size(); ++index) {
        const Graph& graph = document_.graphs[index];
        usize inputs = 0;
        usize outputs = 0;
        for (const GraphNode& node : graph.nodes) {
            inputs += registry_.IsGraphInput(node.type) ? 1 : 0;
            outputs += registry_.IsGraphOutput(node.type) ? 1 : 0;
            // Graph.Collapsed마다 하위 그래프가 하나다(GI16). 둘째 그래프는 AddGraph가 막는다.
            if (registry_.IsCollapsed(node.type) && owners.OwnedBy(node.id).IsEmpty()) {
                return Fail(GraphCommandReason::BoundaryNode, graph.id, node.id);
            }
        }

        // 경계 노드가 각각 하나다(GI15).
        const bool collapsed = graph.role == GraphRole::Collapsed;
        if (collapsed && (inputs != 1 || outputs != 1)) {
            return Fail(GraphCommandReason::BoundaryNode, graph.id);
        }

        if (!collapsed && SubgraphIsZero(graph.ownerNode)) {
            continue;
        }

        // 주인이 다른 그래프에 있고 이 그래프를 가질 수 있는 종류이며, 주인을 따라 올라가면 끝난다
        // (GI16·GI17). 순환은 노드를 놓을 때 까닭을 붙여 거부하고(CheckPlacement·MoveNodesToGraph),
        // 여기서는 어떤 길로든 순환이 남지 않게 한다.
        const usize parent = owners.ParentOf(index);
        if (parent != IndexNone && !owners.EndsAtRoot(index)) {
            return Fail(GraphCommandReason::OwnerCycle, graph.id, graph.ownerNode);
        }

        if (parent == IndexNone ||
            !CanOwnGraph(registry_, document_.domain, *owners.OwnerNode(index), graph)) {
            return Fail(collapsed ? GraphCommandReason::BoundaryNode
                                  : GraphCommandReason::OwnerInvalid,
                        graph.id, graph.ownerNode);
        }
    }

    return Result<void>::Success();
}

Result<void> GraphMutatorCore::ApplyBoundaryOp(GraphPatchOp& op, bool record) noexcept {
    Graph* graph = FindGraph(op.graph);
    if (graph == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (record) {
        // 기록할 자리를 먼저 잡아 바꾼 뒤에는 실패하지 않게 한다(그래프 하나 + 부모 하나 + 경계
        // 노드들).
        constexpr usize GraphAndParentChanges = 2;
        usize changes = GraphAndParentChanges;
        for (const GraphNode& node : graph->nodes) {
            changes += registry_.IsBoundary(node.type) ? 1 : 0;
        }

        if (auto reserved = pending_.changes.TryEnsureCapacity(pending_.changes.Size() + changes);
            !reserved) {
            return reserved;
        }
    }

    SubgraphSwap(graph->inputs, op.graphValue.inputs);
    SubgraphSwap(graph->outputs, op.graphValue.outputs);
    op.replaced = true;
    if (!record) {
        return Result<void>::Success();
    }

    ROCKS_ASSERT(
        Record(GraphChangeKind::GraphBoundaryChanged, op.graph, Guid{}, Guid{}, Name(), Name(), 0));
    for (const GraphNode& node : graph->nodes) {
        if (registry_.IsBoundary(node.type)) {
            ROCKS_ASSERT(Record(GraphChangeKind::NodePinsChanged, op.graph, node.id, Guid{}, Name(),
                                Name(), 0));
        }
    }

    const Guid parent = ParentGraph(*graph);
    if (!SubgraphIsZero(parent)) {
        ROCKS_ASSERT(Record(GraphChangeKind::NodePinsChanged, parent, graph->ownerNode, Guid{},
                            Name(), Name(), 0));
    }

    return Result<void>::Success();
}

} // namespace rocks::nodegraph::detail
