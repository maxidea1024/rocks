#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialEdgeMove.h"

#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

bool IsRetainedMaterialPin(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                           Guid node, Name key) noexcept {
    const nodegraph::GraphNode* found = view.FindNode(graph, node);
    if (found == nullptr) {
        return false;
    }

    for (const nodegraph::RetainedPin& pin : found->retainedPins) {
        if (pin.key == key) {
            return true;
        }
    }

    return false;
}

Result<void> MoveMaterialEdge(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                              const nodegraph::GraphEdge& edge, const nodegraph::GraphEdge& moved,
                              nodegraph::GraphCommandList& commands) noexcept {
    const bool keepsFrom = edge.fromNode == moved.fromNode && edge.fromPin == moved.fromPin;
    const bool keepsTo = edge.toNode == moved.toNode && edge.toPin == moved.toPin;
    if ((keepsFrom && IsRetainedMaterialPin(view, graph, edge.fromNode, edge.fromPin)) ||
        (keepsTo && IsRetainedMaterialPin(view, graph, edge.toNode, edge.toPin))) {
        const Result<void> added = commands.InsertEdge(graph.id, moved);
        return added ? commands.Disconnect(graph.id, edge) : Result<void>::Failure(added.Error());
    }

    const Result<void> cut = commands.Disconnect(graph.id, edge);
    return cut ? commands.InsertEdge(graph.id, moved) : Result<void>::Failure(cut.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
