#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantWindowParts.h"

#include "../Session/PlantPlanSources.h"
#include "../Subgraph/PlantGraphNames.h"
#include "../Subgraph/PlantGraphNavigator.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphPlan.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphNodes.h>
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

// node의 입력 pin에 이은 것이 있는지다.
bool IsConnectedIn(const nodegraph::Graph& graph, Guid node, StringView pin,
                   const PlantGraphNodeRegistry& nodes) noexcept {
    const auto key = nodes.Names().TryFind(pin);
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (key && edge.toNode == node && edge.toPin == key.Value()) {
            return true;
        }
    }

    return false;
}

// 안쪽 노드의 이름이다. 읽지 못하면 비운다. 오류: 할당 실패.
Result<void> ReadInsideNodeName(Allocator& allocator, const PlantProblemListing& listing,
                                const PlantGraphProblem& problem, String& out) noexcept {
    out.Clear();
    if (problem.insideNode == Guid{}) {
        return Result<void>::Success();
    }

    SoftObjectRef<PlantGraph> inside(allocator);
    if (auto assigned = inside.TryAssign(problem.insideAsset, StringView()); !assigned) {
        return assigned;
    }

    auto read = listing.sources.Graphs().Read(
        inside,
        PlantSubgraphSource::Reader::CreateLambda([&](const nodegraph::GraphDocument& document,
                                                      Span<const PlantGraphParameter>) noexcept {
            const nodegraph::GraphReadView view(document, listing.nodes.Registry());
            const nodegraph::Graph* const graph = view.FindGraph(problem.insideGraph);
            const nodegraph::GraphNode* const node =
                graph != nullptr ? view.FindNode(*graph, problem.insideNode) : nullptr;
            nodegraph::GraphNodeTitle title(allocator);
            auto titled = node != nullptr
                              ? nodegraph::ReadGraphNodeTitle(view, *node, allocator, title)
                              : Result<void>::Success();
            out = Move(title.name);
            return titled;
        }));
    // 그사이에 지워졌을 수 있다.
    return !read && read.Error() == ErrorCode::OutOfMemory ? Move(read) : Result<void>::Success();
}

Result<void> AddPlantDiagnostic(Allocator& allocator, const PlantGraphProblem& problem,
                                const PlantProblemListing& listing,
                                nodegraph::GraphDiagnosticList& out) noexcept {
    StringBuilder text(allocator);
    auto written = text.TryAppend(PlantGraphProblemMessage(problem.kind));
    const StringView counted = PlantGraphProblemCounts(problem.kind);
    if (written && !counted.IsEmpty() && problem.count != 0) {
        written = text.TryAppendFormat(" ({} {})", counted, problem.count);
    }

    if (written && problem.error != ErrorCode::None) {
        written = text.TryAppendFormat(" ({})", ErrorCodeName(problem.error));
    }

    if (written && !problem.insideAsset.IsNull()) {
        String graph(allocator);
        String node(allocator);
        written = ReadPlantAssetName(listing.assets, problem.insideAsset, graph);
        written = written ? ReadInsideNodeName(allocator, listing, problem, node) : Move(written);
        if (written && !graph.IsEmpty()) {
            written = node.IsEmpty() ? text.TryAppendFormat(" (in {})", graph)
                                     : text.TryAppendFormat(" (in {}, {})", graph, node);
        }
    }

    return written ? out.Add(problem.IsWarning() ? nodegraph::GraphDiagnosticSeverity::Warning
                                                 : nodegraph::GraphDiagnosticSeverity::Error,
                             static_cast<uint32>(problem.kind), listing.graph.value, problem.graph,
                             problem.node, Name(), text.View())
                   : Move(written);
}

} // namespace

bool IsPlantNodeViewable(Allocator& allocator, const PlantGraphNodeRegistry& nodes,
                         const nodegraph::GraphDocument& document, const nodegraph::Graph& graph,
                         const nodegraph::GraphNode& node) noexcept {
    const PlantGraphCatalog& catalog = nodes.Catalog();
    if (const PlantNodeType* const type = catalog.Find(node.type)) {
        return !IsPlantSettingsPin(type->output);
    }

    if (catalog.SettingsOf(node.type) == nullptr) {
        return true;
    }

    if (node.type == catalog.TypeName(PlantGraphInputNodeType) &&
        !IsConnectedIn(graph, node.id, PlantGraphInputPreviewPin, nodes)) {
        return false;
    }

    nodegraph::PinList pins(allocator);
    if (!nodes.Registry().CollectPins(document, graph, node, pins)) {
        // 읽을 수 없는 까닭을 계산이 알린다.
        return true;
    }

    // Graph Output에는 입력뿐이다.
    const auto shown = node.type == catalog.TypeName(PlantGraphOutputNodeType)
                           ? nodegraph::PinDirection::Input
                           : nodegraph::PinDirection::Output;
    bool hasPins = false;
    for (const nodegraph::PinDescriptor& pin : pins.View()) {
        if (pin.direction != shown) {
            continue;
        }

        hasPins = true;
        if (!IsPlantSettingsPin(static_cast<PlantPinType>(pin.type))) {
            return true;
        }
    }

    return !hasPins;
}

Guid FirstViewedPlantNode(Allocator& allocator, const PlantGraphNodeRegistry& nodes,
                          const nodegraph::GraphDocument& document) noexcept {
    const PlantGraphCatalog& catalog = nodes.Catalog();
    const Name exportType = catalog.TypeName(PlantExportNodeType);
    const Name outputType = catalog.TypeName(PlantGraphOutputNodeType);
    Guid output{};
    Guid loose{};
    for (const nodegraph::Graph& graph : document.graphs) {
        if (graph.id != document.mainGraph) {
            continue;
        }

        for (const nodegraph::GraphNode& node : graph.nodes) {
            if (node.type == exportType) {
                return node.id;
            }

            Guid& found = node.type == outputType ? output : loose;
            if (found == Guid{} && catalog.SettingsOf(node.type) != nullptr &&
                !IsConnectedOut(graph, node.id) &&
                IsPlantNodeViewable(allocator, nodes, document, graph, node)) {
                found = node.id;
            }
        }
    }

    return output != Guid{} ? output : loose;
}

Result<void> ListPlantProblems(Allocator& allocator, Span<const PlantGraphProblem> problems,
                               const PlantProblemListing& listing,
                               nodegraph::GraphDiagnosticList& out,
                               Array<PlantGraphPlace>& places) noexcept {
    for (PlantGraphProblem problem : problems) {
        if (problem.kind == PlantGraphProblemKind::MeshLoading) {
            continue;
        }

        listing.sources.Resolved().Origins().Explain(problem);
        if (auto added = AddPlantDiagnostic(allocator, problem, listing, out); !added) {
            return added;
        }

        PlantGraphPlace place;
        if (!problem.insideAsset.IsNull()) {
            place = {problem.insideAsset, problem.insideGraph, problem.insideNode};
        } else if (listing.opensGraph) {
            place = {listing.graph, problem.graph, problem.node};
        }

        if (auto added = places.TryPushBack(place); !added) {
            return added;
        }
    }

    return Result<void>::Success();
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
