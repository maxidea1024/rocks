#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantWindowParts.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphPlan.h>
#include <ToolElements/Docking/DockManager.h>
#include <ToolElements/Docking/DockTabSpawners.h>

namespace rocks::plant {

namespace {

// 결과를 다른 노드로 보내는지다.
bool IsConnectedOut(const nodegraph::Graph& graph, Guid node) noexcept {
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (edge.fromNode == node) {
            return true;
        }
    }

    return false;
}

} // namespace

bool IsPlantNodeViewable(const PlantGraphCatalog& catalog,
                         const nodegraph::GraphNode& node) noexcept {
    const PlantNodeType* const type = catalog.Find(node.type);
    return type == nullptr || !IsPlantSettingsPin(type->output);
}

Guid FirstViewedPlantNode(const PlantGraphCatalog& catalog,
                          const nodegraph::GraphDocument& document) noexcept {
    const Name exportType = catalog.TypeName(PlantExportNodeType);
    Guid found{};
    for (const nodegraph::Graph& graph : document.graphs) {
        if (graph.id != document.mainGraph) {
            continue;
        }

        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type == exportType) {
                return node.id;
            }

            if (found == Guid{} && catalog.Find(node.type) != nullptr &&
                IsPlantNodeViewable(catalog, node) && !IsConnectedOut(graph, node.id)) {
                found = node.id;
            }
        }
    }

    return found;
}

Result<void> AddPlantDiagnostic(Allocator& allocator, const PlantGraphProblem& problem,
                                AssetId asset, nodegraph::GraphDiagnosticList& out) noexcept {
    StringBuilder text(allocator);
    if (auto written = text.TryAppend(PlantGraphProblemMessage(problem.kind)); !written) {
        return written;
    }

    const StringView counted = PlantGraphProblemCounts(problem.kind);
    if (!counted.IsEmpty() && problem.count != 0) {
        if (auto written = text.TryAppendFormat(" ({} {})", counted, problem.count); !written) {
            return written;
        }
    }

    if (problem.error != ErrorCode::None) {
        if (auto written = text.TryAppendFormat(" ({})", ErrorCodeName(problem.error)); !written) {
            return written;
        }
    }

    return out.Add(problem.IsWarning() ? nodegraph::GraphDiagnosticSeverity::Warning
                                       : nodegraph::GraphDiagnosticSeverity::Error,
                   static_cast<uint32>(problem.kind), asset.value, problem.graph, problem.node,
                   Name(), text.View());
}

Result<void> AddPlantTab(Allocator& allocator, ui::DockManager& area,
                         const SharedPtr<ui::TextShaper>& shaper, const PlantTab& tab) noexcept {
    auto spawner = ui::MakeDockTabSpawner(allocator, shaper, tab.title, tab.content, tab.lease);
    if (!spawner) {
        return Result<void>::Failure(spawner.Error());
    }

    if (auto added = area.RegisterSpawner(tab.id, Text(tab.title), {}, ui::DockRole::Panel, true,
                                          true, Move(spawner.Value()));
        !added) {
        return added;
    }

    return area.SetTabIcon(tab.id, tab.icon);
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
