#include "PlantSubgraphOpener.h"

#include "../Graph/PlantNodeWorks.h"
#include "../Parameters/PlantParameterApplying.h"

#include <Base/InitializerList.h>
#include <ContentHashing/DeriveGuid.h>
#include <NodeGraph/GraphClone.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <PlantGraph/Subgraph/PlantSubgraphSettings.generated.h>
#include <PlantGraphTools/Subgraph/PlantGraphPins.h>
#include <PlantGraphTools/Subgraph/PlantSubgraphNodes.h>

// Subgraph를 펼친다(Docs/Design/Foliage 21.10절).
namespace rocks::plant {

namespace {

constexpr StringView InsideIdDomain = "Rocks.PlantGraph.Subgraph.v1";
constexpr StringView InsideEntryDomain = "Rocks.PlantGraph.SubgraphEntry.v1";
constexpr StringView InsideExitDomain = "Rocks.PlantGraph.SubgraphExit.v1";

Guid InsideId(const Guid& outer, const Guid& inner) noexcept {
    return DeriveGuid(InsideIdDomain, outer, inner);
}

const nodegraph::Graph* FindGraph(const nodegraph::GraphDocument& document,
                                  const Guid& id) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        if (graph.id == id) {
            return &graph;
        }
    }

    return nullptr;
}

Name TypeOfNode(const nodegraph::Graph& graph, const Guid& id) noexcept {
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (node.id == id) {
            return node.type;
        }
    }

    return Name();
}

// 문서의 잘못이 아니라 부른 쪽이나 메모리의 문제인 오류인지다.
bool StopsOpening(ErrorCode error) noexcept {
    return error == ErrorCode::OutOfMemory || error == ErrorCode::WrongThread;
}

} // namespace

PlantSubgraphOpener::PlantSubgraphOpener(const Settings& settings) noexcept
    : settings_(settings), allocator_(settings.document.graphs.GetAllocator()),
      inputType_(settings.nodes.Catalog().TypeName(PlantGraphInputNodeType)),
      outputType_(settings.nodes.Catalog().TypeName(PlantGraphOutputNodeType)),
      subgraphType_(settings.nodes.Catalog().TypeName(PlantSubgraphNodeType)),
      exportType_(settings.nodes.Catalog().TypeName(PlantExportNodeType)), levels_(allocator_),
      levelOf_(allocator_) {
}

Result<void> PlantSubgraphOpener::Run(AssetId self) noexcept {
    if (auto turned = TurnPinsIntoReroutes(); !turned) {
        return turned;
    }

    Level root;
    root.asset = self;
    auto step = levels_.TryPushBack(root);
    if (step) {
        step = levelOf_.TryResize(settings_.document.graphs.Size());
    }

    // 펼친 그래프는 뒤에 붙으므로 그 안의 Subgraph도 차례로 만난다.
    for (Place place; step && place.graph < settings_.document.graphs.Size(); ++place.graph) {
        for (place.node = 0;
             step && place.node < settings_.document.graphs[place.graph].nodes.Size();
             ++place.node) {
            if (At(place).type == subgraphType_) {
                step = Open(place);
            }
        }
    }

    return step;
}

Result<void> PlantSubgraphOpener::TurnPinsIntoReroutes() noexcept {
    const nodegraph::NodeTypeRegistry& registry = settings_.nodes.Registry();
    auto in = settings_.nodes.Names().TryIntern(nodegraph::ReroutePinIn);
    auto out = settings_.nodes.Names().TryIntern(nodegraph::ReroutePinOut);
    if (!in || !out) {
        return Result<void>::Failure(!in ? in.Error() : out.Error());
    }

    for (nodegraph::Graph& graph : settings_.document.graphs) {
        for (nodegraph::GraphEdge& edge : graph.edges) {
            const Name to = TypeOfNode(graph, edge.toNode);
            if (to == inputType_ || to == outputType_) {
                edge.toPin = in.Value();
            }

            if (TypeOfNode(graph, edge.fromNode) == inputType_) {
                edge.fromPin = out.Value();
            }
        }

        for (nodegraph::GraphNode& node : graph.nodes) {
            if (node.type == inputType_ || node.type == outputType_) {
                node.type = registry.RerouteType();
                node.typeSchemaVersion = nodegraph::RerouteSchemaVersion;
                node.properties.bytes.Clear();
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PlantSubgraphOpener::Open(const Place& place) noexcept {
    const uint32 level = levelOf_[place.graph];
    PlantSubgraphSettings node(allocator_);
    nodegraph::GraphDocument inside(allocator_);
    auto unopened = ReadInside(place, level, node, inside);
    if (!unopened) {
        return Result<void>::Failure(unopened.Error());
    }

    return unopened.Value().kind == PlantGraphProblemKind::None
               ? Insert(place, level, node, inside)
               : settings_.origins.Add(unopened.Value());
}

Result<PlantNodeOrigins::Unopened>
PlantSubgraphOpener::ReadInside(const Place& place, uint32 level, PlantSubgraphSettings& node,
                                nodegraph::GraphDocument& inside) noexcept {
    using Read = Result<PlantNodeOrigins::Unopened>;
    const Guid id = At(place).id;
    const auto refuse = [&id](PlantGraphProblemKind kind,
                              ErrorCode error = ErrorCode::None) noexcept {
        return StopsOpening(error) ? Read::Failure(error) : Read::Success({id, kind, error});
    };
    const PlantSettingsSource record{.allocator = allocator_,
                                     .objects = settings_.objects,
                                     .access = settings_.access,
                                     .record = At(place).properties.bytes.View()};
    if (auto loaded = LoadPlantSettings(record, node); !loaded) {
        return refuse(PlantGraphProblemKind::BadSettings, loaded.Error());
    }

    if (node.graph.IsNull()) {
        return refuse(PlantGraphProblemKind::BadSubgraph);
    }

    for (uint32 at = level;; at = levels_[at].parent) {
        if (levels_[at].asset == node.graph.asset) {
            return refuse(PlantGraphProblemKind::SubgraphCycle);
        }

        if (at == 0) {
            break;
        }
    }

    if (levels_[level].depth >= PlantSubgraphMaxDepth) {
        return refuse(PlantGraphProblemKind::SubgraphTooDeep);
    }

    PlantGraphPins pins(allocator_);
    Array<PlantGraphProblem> found(allocator_);
    struct Reading {
        PlantSubgraphOpener& self;
        PlantSubgraphSettings& node;
        PlantGraphPins& pins;
        Array<PlantGraphProblem>& found;
        nodegraph::GraphDocument& inside;
    } reading{*this, node, pins, found, inside};
    auto read = settings_.source.Read(
        node.graph,
        PlantSubgraphSource::Reader::CreateLambda(
            [&reading](const nodegraph::GraphDocument& document,
                       Span<const PlantGraphParameter> parameters) noexcept {
                const Settings& settings = reading.self.settings_;
                auto listed = ListPlantGraphPins(settings.nodes, settings.objects, settings.access,
                                                 document, reading.pins);
                return listed ? ApplyPlantParameters(settings.nodes, settings.objects,
                                                     settings.access, document, parameters,
                                                     reading.node.overrides.View(), reading.found,
                                                     reading.inside)
                              : Move(listed);
            }));
    // 안쪽 값의 문제는 이 노드의 것으로 알린다. 어느 값인지는 parameter에 남는다.
    PlantGraphProblemKind failed = PlantGraphProblemKind::BadSubgraph;
    for (PlantGraphProblem& problem : found) {
        if (!problem.IsWarning()) {
            failed = problem.kind;
            continue;
        }

        problem.node = id;
        problem.graph = settings_.document.graphs[place.graph].id;
        settings_.origins.Explain(problem);
        if (auto added = settings_.problems.TryPushBack(problem); !added) {
            return Read::Failure(added.Error());
        }
    }

    if (!read) {
        return refuse(failed, read.Error());
    }

    if (inside.domain != settings_.nodes.Catalog().Domain() ||
        FindGraph(inside, inside.mainGraph) == nullptr) {
        return refuse(PlantGraphProblemKind::BadSubgraph, ErrorCode::InvalidArgument);
    }

    if (pins.hasCollapsedPins) {
        return refuse(PlantGraphProblemKind::CollapsedGraphPin);
    }

    return AreSamePlantPins(pins.inputs, node.inputs) &&
                   AreSamePlantPins(pins.outputs, node.outputs)
               ? refuse(PlantGraphProblemKind::None)
               : refuse(PlantGraphProblemKind::StaleSubgraph);
}

Result<void> PlantSubgraphOpener::Insert(const Place& place, uint32 parent,
                                         const PlantSubgraphSettings& node,
                                         const nodegraph::GraphDocument& inside) noexcept {
    auto collapsed = settings_.nodes.Names().TryIntern(nodegraph::CollapsedNodeTypeName);
    if (!collapsed) {
        return Result<void>::Failure(collapsed.Error());
    }

    const Guid outer = At(place).id;
    Level level;
    level.asset = node.graph.asset;
    level.parent = parent;
    level.depth = levels_[parent].depth + 1;
    level.rootNode = parent == 0 ? outer : levels_[parent].rootNode;
    level.rootGraph =
        parent == 0 ? settings_.document.graphs[place.graph].id : levels_[parent].rootGraph;
    const auto number = static_cast<uint32>(levels_.Size());
    if (auto added = levels_.TryPushBack(level); !added) {
        return added;
    }

    for (const nodegraph::Graph& source : inside.graphs) {
        const bool isMain = source.id == inside.mainGraph;
        nodegraph::Graph graph(allocator_);
        graph.id = InsideId(outer, source.id);
        graph.role = isMain ? nodegraph::GraphRole::Collapsed : source.role;
        graph.domainRole = source.domainRole;
        graph.ownerNode = isMain ? outer : InsideId(outer, source.ownerNode);
        auto step = graph.inputs.TryAppend(source.inputs.View());
        if (step) {
            step = graph.outputs.TryAppend(source.outputs.View());
        }

        if (step) {
            step = InsertNodes(source, outer, number, graph);
        }

        if (step) {
            step = InsertEdges(source, outer, graph);
        }

        if (step && isMain) {
            step = InsertBoundary(outer, number, node, graph);
        }

        if (step) {
            step = settings_.document.graphs.TryPushBack(Move(graph));
        }

        if (step) {
            step = levelOf_.TryPushBack(number);
        }

        if (!step) {
            return step;
        }
    }

    nodegraph::GraphNode& opened = At(place);
    opened.type = collapsed.Value();
    opened.typeSchemaVersion = nodegraph::BoundarySchemaVersion;
    opened.properties.bytes.Clear();
    return Result<void>::Success();
}

Result<void> PlantSubgraphOpener::InsertNodes(const nodegraph::Graph& source, Guid outer,
                                              uint32 level, nodegraph::Graph& out) noexcept {
    for (const nodegraph::GraphNode& node : source.nodes) {
        // 핀은 경계가 되고, 안쪽의 것은 내보내지 않는다.
        if (node.type == inputType_ || node.type == outputType_ || node.type == exportType_) {
            continue;
        }

        nodegraph::GraphNode copy(allocator_);
        auto step = nodegraph::CloneGraphNode(node, copy);
        copy.id = InsideId(outer, node.id);
        if (step) {
            step =
                settings_.origins.Add({copy.id, levels_[level].rootNode, levels_[level].rootGraph,
                                       levels_[level].asset, node.id, source.id});
        }

        if (step) {
            step = out.nodes.TryPushBack(Move(copy));
        }

        if (!step) {
            return step;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantSubgraphOpener::InsertEdges(const nodegraph::Graph& source, Guid outer,
                                              nodegraph::Graph& out) noexcept {
    for (const nodegraph::GraphEdge& edge : source.edges) {
        const Name from = TypeOfNode(source, edge.fromNode);
        const Name to = TypeOfNode(source, edge.toNode);
        // Preview는 안쪽 그래프를 혼자 볼 때만 쓴다.
        if (to == inputType_ || to == exportType_) {
            continue;
        }

        nodegraph::GraphEdge copy = edge;
        copy.fromNode = InsideId(outer, edge.fromNode);
        copy.toNode = InsideId(outer, edge.toNode);
        if (from == inputType_) {
            auto key = PlantSubgraphPinKey(settings_.nodes.Names(), edge.fromNode);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            copy.fromNode = DeriveGuid(InsideEntryDomain, outer, outer);
            copy.fromPin = key.Value();
        }

        if (to == outputType_) {
            auto key = PlantSubgraphPinKey(settings_.nodes.Names(), edge.toNode);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            copy.toNode = DeriveGuid(InsideExitDomain, outer, outer);
            copy.toPin = key.Value();
        }

        if (auto added = out.edges.TryPushBack(copy); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantSubgraphOpener::InsertBoundary(Guid outer, uint32 level,
                                                 const PlantSubgraphSettings& node,
                                                 nodegraph::Graph& out) noexcept {
    NamePool& names = settings_.nodes.Names();
    const nodegraph::GraphSchema* const schema =
        settings_.nodes.Registry().FindSchema(settings_.nodes.Catalog().Domain());
    const Span<const nodegraph::PinTypeInfo> types =
        schema != nullptr ? schema->PinTypes().types : Span<const nodegraph::PinTypeInfo>();
    for (const bool isInput : {true, false}) {
        auto type = names.TryIntern(isInput ? nodegraph::GraphInputNodeTypeName
                                            : nodegraph::GraphOutputNodeTypeName);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        nodegraph::GraphNode boundary(allocator_);
        boundary.id = DeriveGuid(isInput ? InsideEntryDomain : InsideExitDomain, outer, outer);
        boundary.type = type.Value();
        boundary.typeSchemaVersion = nodegraph::BoundarySchemaVersion;
        auto step =
            settings_.origins.Add({boundary.id, levels_[level].rootNode, levels_[level].rootGraph,
                                   levels_[level].asset, Guid{}, Guid{}});
        if (step) {
            step = out.nodes.TryPushBack(Move(boundary));
        }

        Array<nodegraph::GraphBoundaryPin>& pins = isInput ? out.inputs : out.outputs;
        pins.Clear();
        for (const PlantSubgraphPin& pin : isInput ? node.inputs : node.outputs) {
            auto key = PlantSubgraphPinKey(names, pin.id);
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            // 펼친 노드의 핀을 읽는 쪽이 보일 수 있는 출력을 고를 때 형식을 본다.
            const usize typeIndex = static_cast<usize>(pin.type);
            auto typeName = typeIndex < types.Size() ? names.TryIntern(types[typeIndex].name)
                                                     : Result<Name>::Success(Name());
            if (!typeName) {
                return Result<void>::Failure(typeName.Error());
            }

            nodegraph::GraphBoundaryPin made;
            made.key = key.Value();
            made.type = typeName.Value();
            if (step) {
                step = pins.TryPushBack(made);
            }
        }

        if (!step) {
            return step;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
