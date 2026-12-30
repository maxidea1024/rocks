#pragma once

#include <NodeGraph/NodeTypeRegistry.h>

#include "MaterialGraphFixture.h"

// 접힌 하위 그래프(Graph.Collapsed)를 만드는 시험 도우미다(Docs/Design/MaterialSystem 6.12절 개정
// 56).
namespace material_collapsed_fixture {

using namespace rocks;
using namespace rocks::material;
using namespace material_graph_fixture;

inline constexpr StringView InKey = "In";
inline constexpr StringView OutKey = "Out";

// 접힌 노드 하나와 그 하위 그래프(입력 In·출력 Out 경계)를 만든다. parent는 접힌 노드가 들어갈
// 그래프 번호다. 하위 그래프 번호는 graphIndex에, 경계 노드는 input·output에 돌려준다.
struct Collapsed {
    Guid node{};
    usize graphIndex = 0;
    Guid input{};
    Guid output{};
};

inline Guid AddNodeTo(GraphFixture& fixture, usize graphIndex, StringView type,
                      const Array<uint8>& properties) noexcept {
    const Guid id{NodeIdHigh, ++fixture.nextId};
    nodegraph::GraphNode node(fixture.env.allocator);
    node.id = id;
    node.type = fixture.env.Intern(type);
    node.typeSchemaVersion = 1;
    fixture.ready = node.properties.bytes.TryAppend(properties.View()).IsOk() &&
                    fixture.document.graphs[graphIndex].nodes.TryPushBack(Move(node)).IsOk() &&
                    fixture.ready;
    return id;
}

inline void ConnectIn(GraphFixture& fixture, usize graphIndex, Guid from, StringView fromPin,
                      Guid to, StringView toPin) noexcept {
    nodegraph::GraphEdge edge;
    edge.fromNode = from;
    edge.fromPin = fixture.env.Intern(fromPin);
    edge.toNode = to;
    edge.toPin = fixture.env.Intern(toPin);
    fixture.ready =
        fixture.document.graphs[graphIndex].edges.TryPushBack(edge).IsOk() && fixture.ready;
}

inline Collapsed AddCollapsed(GraphFixture& fixture, usize parent, Guid graphId) noexcept {
    Collapsed made;
    made.node = AddNodeTo(fixture, parent, nodegraph::CollapsedNodeTypeName,
                          Array<uint8>(fixture.env.allocator));
    nodegraph::Graph sub(fixture.env.allocator);
    sub.id = graphId;
    sub.role = nodegraph::GraphRole::Collapsed;
    sub.ownerNode = made.node;
    nodegraph::GraphBoundaryPin in;
    in.key = fixture.env.Intern(InKey);
    nodegraph::GraphBoundaryPin out;
    out.key = fixture.env.Intern(OutKey);
    fixture.ready = sub.inputs.TryPushBack(in).IsOk() && sub.outputs.TryPushBack(out).IsOk() &&
                    fixture.document.graphs.TryPushBack(Move(sub)).IsOk() && fixture.ready;
    made.graphIndex = fixture.document.graphs.Size() - 1;
    made.input = AddNodeTo(fixture, made.graphIndex, nodegraph::GraphInputNodeTypeName,
                           Array<uint8>(fixture.env.allocator));
    made.output = AddNodeTo(fixture, made.graphIndex, nodegraph::GraphOutputNodeTypeName,
                            Array<uint8>(fixture.env.allocator));
    return made;
}

} // namespace material_collapsed_fixture
