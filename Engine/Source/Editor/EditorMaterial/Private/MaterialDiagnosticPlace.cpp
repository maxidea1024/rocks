#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialDiagnosticPlace.h"

#include "NodeTitles/MaterialAssetTitles.h"

#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

MaterialNodePlaceInGraph FindMaterialNode(const nodegraph::GraphDocument& document,
                                          Guid id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.id == id) {
                return {&graph, &node};
            }
        }
    }

    return {};
}

MaterialDiagnosticSite FindMaterialSite(Span<const material::MaterialExpandedSite> sites,
                                        Guid node) noexcept {
    for (const material::MaterialExpandedSite& expanded : sites) {
        if (expanded.site == node) {
            return {expanded.node, expanded.path.View(), expanded.inner};
        }
    }

    return {node, StringView(), {}};
}

Result<void> ReadMaterialNodeTitle(Allocator& allocator, const MaterialAssetTitles* titles,
                                   const nodegraph::GraphReadView& view,
                                   const nodegraph::GraphNode& node,
                                   nodegraph::GraphNodeTitle& out) noexcept {
    return titles != nullptr ? titles->Read(view, node, out)
                             : nodegraph::ReadGraphNodeTitle(view, node, allocator, out);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
