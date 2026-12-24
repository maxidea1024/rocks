#include "BenchGraph.h"

#include <Core/Math/MathUtility.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Move.h>
#include <NodeGraph/GraphValidation.h>

namespace rocks::graph_view_bench {

namespace {

constexpr uint64 BenchIdSeed = 0x42454e43484944ull;
constexpr Guid BenchAsset{0x42454e4348ull, 2};
constexpr nodegraph::PinTypeId BenchFloat = 0;
constexpr uint32 LongWireStride = 97;

nodegraph::GraphEdge BenchEdge(Guid from, Name fromPin, Guid to, Name toPin) noexcept {
    nodegraph::GraphEdge edge;
    edge.fromNode = from;
    edge.fromPin = fromPin;
    edge.toNode = to;
    edge.toPin = toPin;
    return edge;
}

} // namespace

BenchGraph::BenchGraph(Allocator& allocator, uint32 nodeCount) noexcept
    : names(allocator), registry(allocator, names), document(allocator), layout(allocator),
      ids(BenchIdSeed, BenchAsset) {
    ok = Setup(allocator, nodeCount);
}

bool BenchGraph::Setup(Allocator& allocator, uint32 nodeCount) noexcept {
    if (!names.Initialize()) {
        return false;
    }

    auto domain = names.TryIntern("Bench");
    auto type = names.TryIntern("Bench.Add");
    auto pinA = names.TryIntern("A");
    auto pinB = names.TryIntern("B");
    auto result = names.TryIntern("Result");
    if (!domain || !type || !pinA || !pinB || !result || !registry.Initialize()) {
        return false;
    }

    schema.domain = domain.Value();
    const nodegraph::PinDescriptor pins[] = {
        nodegraph::InputPin(pinA.Value(), BenchFloat, "A"),
        nodegraph::InputPin(pinB.Value(), BenchFloat, "B"),
        nodegraph::OutputPin(result.Value(), BenchFloat, "Result")};
    nodegraph::NodeTypeDescriptor descriptor;
    descriptor.type = type.Value();
    descriptor.staticPins = pins;
    descriptor.capabilities =
        nodegraph::DefaultNodeCapabilities | nodegraph::NodeCapabilities::AllowDisable;
    descriptor.menu.displayName = "Add";
    if (!registry.RegisterSchema(schema, ModuleLease()) ||
        !registry.RegisterNodeType(schema.domain, descriptor, ModuleLease())) {
        return false;
    }

    columns = static_cast<uint32>(math::Sqrt(static_cast<float>(nodeCount))) + 1;
    document.domain = schema.domain;
    document.mainGraph = BenchGraphId;
    nodegraph::Graph main(allocator);
    main.id = BenchGraphId;
    main.role = nodegraph::GraphRole::Main;
    nodegraph::GraphLayout places(allocator);
    places.graph = BenchGraphId;
    if (!main.nodes.TryReserve(nodeCount) || !places.nodes.TryReserve(nodeCount) ||
        !main.edges.TryReserve(static_cast<usize>(nodeCount) * 2)) {
        return false;
    }

    for (uint32 index = 0; index < nodeCount; ++index) {
        const uint32 column = index % columns;
        const uint32 row = index / columns;
        nodegraph::GraphNode node(allocator);
        node.id = NodeAt(index);
        node.type = type.Value();
        node.typeSchemaVersion = 1;
        nodegraph::NodeLayout place(allocator);
        place.node = node.id;
        place.position = Vec2(static_cast<float>(column) * BenchNodeSpacing.x,
                              static_cast<float>(row) * BenchNodeSpacing.y);
        bool added = main.nodes.TryPushBack(Move(node)) && places.nodes.TryPushBack(Move(place));
        if (column > 0) {
            added = added && main.edges.TryPushBack(BenchEdge(NodeAt(index - 1), result.Value(),
                                                              NodeAt(index), pinA.Value()));
        }

        if (column > 0 && row > 0) {
            const uint32 source =
                index % LongWireStride == 0 ? row / 2 * columns : index - columns - 1;
            added = added && main.edges.TryPushBack(BenchEdge(NodeAt(source), result.Value(),
                                                              NodeAt(index), pinB.Value()));
        }

        if (!added) {
            return false;
        }
    }

    return document.graphs.TryPushBack(Move(main)) && layout.graphs.TryPushBack(Move(places)) &&
           nodegraph::CanonicalizeGraphDocument(document, &layout, names, allocator);
}

} // namespace rocks::graph_view_bench
