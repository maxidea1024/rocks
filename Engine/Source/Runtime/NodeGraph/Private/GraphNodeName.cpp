#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphNodeName.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/GraphSchema.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks::nodegraph {

Result<bool> ReadGraphNodeName(const GraphReadView& view, const GraphNode& node,
                               Allocator& allocator, String& out) noexcept {
    out.Clear();
    const NodeTypeRegistry& registry = view.Registry();
    const Name domain = view.Document().domain;
    const GraphSchema* schema = registry.FindSchema(domain);
    if (schema == nullptr || registry.FindNodeType(domain, node.type) == nullptr) {
        return Result<bool>::Success(false);
    }

    return schema->ReadNodeName(view, node, allocator, out);
}

Result<NodeNameCheck> BuildGraphNodeRename(const GraphReadView& view, Guid graph, Guid node,
                                           StringView name, Allocator& allocator,
                                           GraphCommandList& out) noexcept {
    using Checked = Result<NodeNameCheck>;
    const Graph* owner = view.FindGraph(graph);
    const GraphNode* target = owner != nullptr ? view.FindNode(*owner, node) : nullptr;
    if (target == nullptr) {
        return Checked::Failure(ErrorCode::NotFound);
    }

    String current(allocator);
    auto named = ReadGraphNodeName(view, *target, allocator, current);
    if (!named) {
        return Checked::Failure(named.Error());
    }

    if (!named.Value()) {
        return Checked::Failure(ErrorCode::Unsupported);
    }

    if (name == current.View()) {
        return Checked::Success(NodeNameCheck{});
    }

    const StringView trimmed = name.TrimAscii();
    if (trimmed.IsEmpty()) {
        return Checked::Success(NodeNameCheck{.issue = NodeNameIssue::Empty});
    }

    if (trimmed == current.View()) {
        return Checked::Success(NodeNameCheck{});
    }

    // FindSchema는 ReadGraphNodeName이 확인했다.
    return view.Registry()
        .FindSchema(view.Document().domain)
        ->BuildNodeRename(view, *owner, *target, trimmed, allocator, out);
}

} // namespace rocks::nodegraph
