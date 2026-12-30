#include "AnimationNodeNames.h"
#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <AnimationGraphTools/AnimationGraphMembers.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/Span.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <NodeGraph/GraphNameOrder.h>

namespace rocks {

namespace animation_graph_members {

using nodegraph::Graph;
using nodegraph::GraphDocument;
using nodegraph::GraphNode;

// 문서에서 노드의 자리다. 번호는 배열의 것이다.
struct NodeSpot {
    uint32 graph = 0;
    uint32 node = 0;
};

// 그래프와 그 주인의 관계다.
struct GraphLink {
    NodeSpot owner;
    uint32 role = 0;
    uint32 graph = 0;
};

bool LinkLess(const GraphLink& left, const GraphLink& right) noexcept {
    if (left.owner.graph != right.owner.graph) {
        return left.owner.graph < right.owner.graph;
    }

    if (left.owner.node != right.owner.node) {
        return left.owner.node < right.owner.node;
    }

    return left.role != right.role ? left.role < right.role : left.graph < right.graph;
}

bool OwnerLess(const GraphLink& link, uint32 graph) noexcept {
    return link.owner.graph < graph;
}

bool NamedNodeLess(const AnimationGraphNamedNode& left,
                   const AnimationGraphNamedNode& right) noexcept {
    const int32 order = nodegraph::CompareNameText(left.name.View(), right.name.View());
    return order != 0 ? order < 0 : nodegraph::CompareGuid(left.place.node, right.place.node) < 0;
}

// 주인을 찾은 그래프의 관계를 주인의 차례로 모은다.
Result<void> CollectLinks(const GraphDocument& document, Allocator& allocator,
                          Array<GraphLink>& out) noexcept {
    HashMap<Guid, NodeSpot> spots(allocator);
    for (usize graph = 0; graph < document.graphs.Size(); ++graph) {
        const Array<GraphNode>& nodes = document.graphs[graph].nodes;
        for (usize node = 0; node < nodes.Size(); ++node) {
            const NodeSpot spot{static_cast<uint32>(graph), static_cast<uint32>(node)};
            if (auto added = spots.FindOrAdd(nodes[node].id, spot); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    for (usize index = 0; index < document.graphs.Size(); ++index) {
        const Graph& graph = document.graphs[index];
        const NodeSpot* owner = spots.Find(graph.ownerNode);
        if (graph.id == document.mainGraph || owner == nullptr) {
            continue;
        }

        const GraphLink link{*owner, graph.domainRole, static_cast<uint32>(index)};
        if (auto pushed = out.TryPushBack(link); !pushed) {
            return pushed;
        }
    }

    algo::Sort(out.View(), &LinkLess);
    return Result<void>::Success();
}

// 주 그래프에서 닿는 그래프를 모은다. 그래프마다 주인이 하나이고 주 그래프에는 없으므로, 주인이
// 서로 물린 문서에서도 끝난다.
Result<void> CollectGraphs(const GraphDocument& document, Allocator& allocator,
                           Array<AnimationGraphMemberGraph>& out) noexcept {
    Array<GraphLink> links(allocator);
    if (auto collected = CollectLinks(document, allocator, links); !collected) {
        return collected;
    }

    // out과 같은 차례의 문서 번호다.
    Array<uint32> sources(allocator);
    for (usize index = 0; index < document.graphs.Size(); ++index) {
        if (!(document.graphs[index].id == document.mainGraph)) {
            continue;
        }

        AnimationGraphMemberGraph main;
        main.graph = document.mainGraph;
        if (auto pushed = out.TryPushBack(main); !pushed) {
            return pushed;
        }

        if (auto pushed = sources.TryPushBack(static_cast<uint32>(index)); !pushed) {
            return pushed;
        }

        break;
    }

    const Span<const GraphLink> ordered(links.Data(), links.Size());
    for (usize parent = 0; parent < out.Size(); ++parent) {
        const uint32 source = sources[parent];
        for (usize index = algo::LowerBound(ordered, source, &OwnerLess);
             index < ordered.Size() && ordered[index].owner.graph == source; ++index) {
            const GraphLink& link = ordered[index];
            AnimationGraphMemberGraph child;
            child.graph = document.graphs[link.graph].id;
            child.owner = document.graphs[link.graph].ownerNode;
            child.parent = static_cast<uint32>(parent);
            if (auto pushed = out.TryPushBack(child); !pushed) {
                return pushed;
            }

            if (auto pushed = sources.TryPushBack(link.graph); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AddNamedNode(const Graph& graph, const GraphNode& node, const AnimationNodeType& type,
                          Allocator& allocator, Array<AnimationGraphNamedNode>& out) noexcept {
    auto read = ReadAnimationNodeName(node, type, allocator);
    if (!read) {
        return read.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(read.Error())
                                                      : Result<void>::Success();
    }

    AnimationGraphNamedNode named(allocator);
    named.place = AnimationGraphMemberNode{graph.id, node.id};
    if (auto assigned = named.name.TryAssign(read.Value()); !assigned) {
        return assigned;
    }

    return out.TryPushBack(Move(named));
}

Result<void> CollectNamedNodes(const GraphDocument& document, const AnimationGraphCatalog& catalog,
                               Allocator& allocator, AnimationGraphMemberList& out) noexcept {
    for (const Graph& graph : document.graphs) {
        for (const GraphNode& node : graph.nodes) {
            const AnimationNodeType* type = catalog.Find(node.type);
            const bool isInput = type != nullptr && type->kind == AnimationNodeKind::InputPose;
            const bool isLayer = type != nullptr && type->key == AnimationLayerNodeKey;
            if (!isInput && !isLayer) {
                continue;
            }

            if (auto added = AddNamedNode(graph, node, *type, allocator,
                                          isInput ? out.inputPoses : out.layers);
                !added) {
                return added;
            }
        }
    }

    algo::Sort(out.inputPoses.View(), &NamedNodeLess);
    algo::Sort(out.layers.View(), &NamedNodeLess);
    return Result<void>::Success();
}

} // namespace animation_graph_members

Result<void> CollectAnimationGraphMembers(const nodegraph::GraphDocument& document,
                                          const AnimationGraphCatalog& catalog,
                                          Allocator& allocator,
                                          AnimationGraphMemberList& out) noexcept {
    using namespace animation_graph_members;
    out.graphs.Clear();
    out.inputPoses.Clear();
    out.layers.Clear();
    AnimationGraphMemberList built(allocator);
    if (auto collected = CollectGraphs(document, allocator, built.graphs); !collected) {
        return collected;
    }

    if (auto collected = CollectNamedNodes(document, catalog, allocator, built); !collected) {
        return collected;
    }

    out = Move(built);
    return Result<void>::Success();
}

Result<void> CollectAnimationParameterReaders(const nodegraph::GraphDocument& document,
                                              const AnimationGraphCatalog& catalog, StringView name,
                                              Allocator& allocator,
                                              Array<AnimationGraphMemberNode>& out) noexcept {
    out.Clear();
    if (NameTextEquals(name, StringView())) {
        return Result<void>::Success();
    }

    for (const nodegraph::Graph& graph : document.graphs) {
        for (const nodegraph::GraphNode& node : graph.nodes) {
            const AnimationNodeType* type = catalog.Find(node.type);
            if (type == nullptr || type->kind != AnimationNodeKind::Parameter) {
                continue;
            }

            auto reads = IsAnimationNodeText(node, *type, AnimationNodeNameField, name, allocator);
            if (!reads) {
                return Result<void>::Failure(reads.Error());
            }

            if (!reads.Value()) {
                continue;
            }

            if (auto pushed = out.TryPushBack(AnimationGraphMemberNode{graph.id, node.id});
                !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
