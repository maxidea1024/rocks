#include <NodeGraphTools/GraphBreakLinks.h>

#include <Core/Algorithms.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::nodegraph {
namespace {

bool SameLink(const GraphEdge& left, const GraphEdge& right) noexcept {
    return left.fromNode == right.fromNode && left.toNode == right.toNode &&
           left.fromPin == right.fromPin && left.toPin == right.toPin;
}

// broken을 뺀 node의 간선이 있는지다.
struct LinkEnds {
    bool incoming = false;
    bool outgoing = false;
};

LinkEnds FindLinkEnds(const Graph& graph, Guid node, Span<const GraphEdge> broken) noexcept {
    LinkEnds ends;
    for (const GraphEdge& edge : graph.edges) {
        const bool into = edge.toNode == node;
        const bool from = edge.fromNode == node;
        if ((!into || ends.incoming) && (!from || ends.outgoing)) {
            continue;
        }

        bool cut = false;
        for (usize index = 0; index < broken.Size() && !cut; ++index) {
            cut = SameLink(broken[index], edge);
        }

        ends.incoming = ends.incoming || (into && !cut);
        ends.outgoing = ends.outgoing || (from && !cut);
    }

    return ends;
}

} // namespace

bool HasLinksAtBothEnds(const GraphReadView& view, Guid graph, Guid node) noexcept {
    const Graph* found = view.FindGraph(graph);
    if (found == nullptr) {
        return false;
    }

    const LinkEnds ends = FindLinkEnds(*found, node, {});
    return ends.incoming && ends.outgoing;
}

Result<void> CollectNodesLosingEnds(const GraphReadView& view, Guid graph,
                                    Span<const GraphEdge> edges, Array<Guid>& out) noexcept {
    out.Clear();
    const Graph* found = view.FindGraph(graph);
    if (found == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 끊는 간선에 닿은 RequiresBothEnds 노드를 겹치지 않게 모은다.
    for (const GraphEdge& edge : edges) {
        const Guid ends[] = {edge.fromNode, edge.toNode};
        for (const Guid& id : ends) {
            const GraphNode* node = view.FindNode(*found, id);
            const RegisteredNodeType* type =
                node != nullptr ? view.Registry().FindNodeType(view.Document().domain, node->type)
                                : nullptr;
            if (type == nullptr ||
                !HasCapability(type->descriptor.capabilities, NodeCapabilities::RequiresBothEnds)) {
                continue;
            }

            const usize at = algo::LowerBound(out.View(), id,
                                              [](const Guid& existing, const Guid& value) noexcept {
                                                  return CompareGuid(existing, value) < 0;
                                              });
            if (at < out.Size() && out[at] == id) {
                continue;
            }

            const LinkEnds before = FindLinkEnds(*found, id, {});
            const LinkEnds after = FindLinkEnds(*found, id, edges);
            if (!before.incoming || !before.outgoing || (after.incoming && after.outgoing)) {
                continue;
            }

            if (auto inserted = out.TryInsert(id, at); !inserted) {
                return inserted;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> BuildBreakLinkCommands(const GraphReadView& view, Guid graph,
                                    Span<const GraphEdge> edges, GraphCommandList& out) noexcept {
    Array<Guid> losing(out.GetAllocator());
    if (auto collected = CollectNodesLosingEnds(view, graph, edges, losing); !collected) {
        return collected;
    }

    for (const GraphEdge& edge : edges) {
        if (auto added = out.Disconnect(graph, edge); !added) {
            return added;
        }
    }

    return losing.IsEmpty() ? Result<void>::Success() : out.RemoveNodes(graph, losing.View());
}

} // namespace rocks::nodegraph
