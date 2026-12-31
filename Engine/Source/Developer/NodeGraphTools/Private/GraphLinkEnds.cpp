#include <Core/Containers/Array.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <NodeGraphTools/GraphLinkEnds.h>

namespace rocks::nodegraph {

namespace graph_link_ends {

bool IsLink(const GraphReadView& view, const GraphNode& node) noexcept {
    const RegisteredNodeType* type =
        view.Registry().FindNodeType(view.Document().domain, node.type);
    return type != nullptr &&
           HasCapability(type->descriptor.capabilities, NodeCapabilities::RequiresBothEnds);
}

// id가 graph에 있고 연결 노드가 아닌지다.
bool IsEnd(const GraphReadView& view, const Graph& graph, Guid id) noexcept {
    const GraphNode* node = view.FindNode(graph, id);
    return node != nullptr && !IsLink(view, *node);
}

} // namespace graph_link_ends

Result<bool> FindGraphLinkEnds(const GraphReadView& view, Guid graph, Guid node, Allocator& scratch,
                               GraphLinkEnds& out) noexcept {
    using namespace graph_link_ends;
    const Graph* found = view.FindGraph(graph);
    const GraphNode* link = found != nullptr ? view.FindNode(*found, node) : nullptr;
    if (link == nullptr || !IsLink(view, *link)) {
        return Result<bool>::Success(false);
    }

    const Span<const GraphEdge> into = view.EdgesInto(*found, node);
    if (into.Size() != 1) {
        return Result<bool>::Success(false);
    }

    Array<GraphEdge> outgoing(scratch);
    if (auto collected = view.CollectEdgesFrom(*found, node, Name(), outgoing); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    if (outgoing.Size() != 1 || !IsEnd(view, *found, into[0].fromNode) ||
        !IsEnd(view, *found, outgoing[0].toNode)) {
        return Result<bool>::Success(false);
    }

    out = GraphLinkEnds{.source = into[0], .target = outgoing[0]};
    return Result<bool>::Success(true);
}

} // namespace rocks::nodegraph
