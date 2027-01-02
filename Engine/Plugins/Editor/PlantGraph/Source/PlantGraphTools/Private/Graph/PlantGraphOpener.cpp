#include "PlantGraphOpener.h"

#include <NodeGraph/GraphClone.h>

// 접힌 노드를 편다(Docs/Design/Foliage 15.5절).
namespace rocks::plant {

namespace {

PlantGraphProblemKind CollapsedProblem(nodegraph::FlattenProblemKind kind) noexcept {
    switch (kind) {
    case nodegraph::FlattenProblemKind::None:
        break;
    case nodegraph::FlattenProblemKind::Disabled:
        return PlantGraphProblemKind::CollapsedDisabled;
    case nodegraph::FlattenProblemKind::MultipleEdges:
        return PlantGraphProblemKind::CollapsedManyEdges;
    case nodegraph::FlattenProblemKind::TooDeep:
        return PlantGraphProblemKind::CollapsedTooDeep;
    case nodegraph::FlattenProblemKind::Loop:
        return PlantGraphProblemKind::Cycle;
    }

    return PlantGraphProblemKind::None;
}

bool HasNodeOfType(const nodegraph::Graph& graph, Name type) noexcept {
    for (const nodegraph::GraphNode& node : graph.nodes) {
        if (node.type == type) {
            return true;
        }
    }

    return false;
}

Name FindNodeTypeName(NamePool& names, StringView text) noexcept {
    auto found = names.TryFind(text);
    return found ? found.Value() : Name();
}

} // namespace

PlantGraphOpener::PlantGraphOpener(Allocator& allocator, const PlantGraphNodeRegistry& nodes,
                                   const nodegraph::GraphDocument& document,
                                   const nodegraph::Graph& main) noexcept
    : allocator_(allocator), nodes_(nodes), document_(document), main_(main),
      collapsedType_(FindNodeTypeName(nodes.Names(), nodegraph::CollapsedNodeTypeName)),
      inputType_(FindNodeTypeName(nodes.Names(), nodegraph::GraphInputNodeTypeName)),
      outputType_(FindNodeTypeName(nodes.Names(), nodegraph::GraphOutputNodeTypeName)),
      places_(allocator), insides_(allocator), flat_(allocator), owners_(allocator),
      targets_(allocator) {
}

Result<void> PlantGraphOpener::Run(Span<const Guid> targets,
                                   Array<PlantGraphProblem>& problems) noexcept {
    if (collapsedType_.IsNone() || !HasNodeOfType(main_, collapsedType_)) {
        return targets_.TryAppend(targets);
    }

    auto opened = Index();
    for (const Guid& target : targets) {
        if (!opened) {
            return opened;
        }

        auto resolved = Resolve(target);
        opened = resolved ? targets_.TryPushBack(resolved.Value())
                          : Result<void>::Failure(resolved.Error());
    }

    if (opened) {
        opened = Flatten(problems);
    }

    if (!opened && problem_.kind != PlantGraphProblemKind::None) {
        if (auto added = problems.TryPushBack(problem_); !added) {
            return added;
        }
    }

    return opened;
}

Result<void> PlantGraphOpener::Index() noexcept {
    for (uint32 graph = 0; graph < document_.graphs.Size(); ++graph) {
        const nodegraph::Graph& found = document_.graphs[graph];
        if (found.role == nodegraph::GraphRole::Collapsed) {
            if (auto added = insides_.Insert(found.ownerNode, graph); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        for (uint32 node = 0; node < found.nodes.Size(); ++node) {
            if (auto added = places_.Insert(found.nodes[node].id, Place{graph, node}); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    return Result<void>::Success();
}

PlantGraphOpener::Source PlantGraphOpener::Fail(PlantGraphProblemKind kind, Guid node,
                                                uint32 graph) noexcept {
    problem_ = {.kind = kind, .node = node, .graph = document_.graphs[graph].id};
    return {};
}

PlantGraphOpener::Source PlantGraphOpener::FollowInput(uint32 graph, Guid node, Name pin) noexcept {
    for (const nodegraph::GraphEdge& edge : document_.graphs[graph].edges) {
        if (edge.toNode == node && edge.toPin == pin) {
            return places_.Find(edge.fromNode) != nullptr
                       ? Source{edge.fromNode, edge.fromPin}
                       : Fail(PlantGraphProblemKind::BadConnection, node, graph);
        }
    }

    return Fail(PlantGraphProblemKind::MissingInput, node, graph);
}

// 재경유가 접힌 노드나 안쪽의 입력 경계를 바로 받으면 그것이다. 그 너머의 문제가 난 자리를 알 수
// 있다. 나머지는 펼친 뒤에 지난다.
PlantGraphOpener::Source
PlantGraphOpener::PassReroute(const Source& source, const nodegraph::Graph& graph) const noexcept {
    const nodegraph::GraphEdge* only = nullptr;
    for (const nodegraph::GraphEdge& edge : graph.edges) {
        if (edge.toNode != source.node) {
            continue;
        }

        if (only != nullptr) {
            return {source.node, Name()};
        }

        only = &edge;
    }

    const Place* const from = only != nullptr ? places_.Find(only->fromNode) : nullptr;
    if (from == nullptr) {
        return {source.node, Name()};
    }

    const Name type = document_.graphs[from->graph].nodes[from->node].type;
    const bool isCrossing = type == collapsedType_ || (type == inputType_ && !inputType_.IsNone());
    return isCrossing ? Source{only->fromNode, only->fromPin} : Source{source.node, Name()};
}

PlantGraphOpener::Source PlantGraphOpener::Pass(const Source& source, const Place& place) noexcept {
    const nodegraph::Graph& graph = document_.graphs[place.graph];
    const Name type = graph.nodes[place.node].type;
    if (type == inputType_ && !inputType_.IsNone()) {
        // 안쪽의 입력 경계다. 바깥의 접힌 노드에 들어오는 값이다.
        const Place* const owner = places_.Find(graph.ownerNode);
        if (owner == nullptr || graph.inputs.IsEmpty()) {
            return Fail(PlantGraphProblemKind::NoOutput, source.node, place.graph);
        }

        return FollowInput(owner->graph, graph.ownerNode,
                           source.pin.IsNone() ? graph.inputs[0].key : source.pin);
    }

    if (nodes_.Registry().IsReroute(type)) {
        return PassReroute(source, graph);
    }

    uint32 inside = None;
    if (type == collapsedType_) {
        const uint32* const found = insides_.Find(source.node);
        inside = found != nullptr ? *found : None;
    } else if (type == outputType_ && !outputType_.IsNone()) {
        inside = place.graph;
    }

    if (inside == None) {
        return {source.node, Name()};
    }

    const nodegraph::Graph& sub = document_.graphs[inside];
    for (const nodegraph::GraphNode& node : sub.nodes) {
        if (node.type == outputType_ && !sub.outputs.IsEmpty()) {
            return FollowInput(inside, node.id,
                               source.pin.IsNone() ? sub.outputs[0].key : source.pin);
        }
    }

    return Fail(PlantGraphProblemKind::NoOutput, source.node, place.graph);
}

Result<Guid> PlantGraphOpener::Resolve(Guid target) noexcept {
    const Place* place = places_.Find(target);
    if (place == nullptr) {
        return Result<Guid>::Failure(ErrorCode::NotFound);
    }

    // 경계만으로 된 순환에서 끝나게 노드 수까지만 간다.
    const uint32 targetGraph = place->graph;
    Source source{target, Name()};
    for (usize step = 0; step <= places_.Count(); ++step) {
        const Source next = Pass(source, *place);
        if (problem_.kind != PlantGraphProblemKind::None) {
            return Result<Guid>::Failure(ErrorCode::InvalidArgument);
        }

        if (next.node == source.node) {
            return Result<Guid>::Success(source.node);
        }

        source = next;
        place = places_.Find(source.node);
    }

    Fail(PlantGraphProblemKind::Cycle, target, targetGraph);
    return Result<Guid>::Failure(ErrorCode::InvalidArgument);
}

uint32 PlantGraphOpener::FindOutermost(Guid id) const noexcept {
    for (usize depth = 0; depth <= document_.graphs.Size(); ++depth) {
        const Place* const place = places_.Find(id);
        if (place == nullptr) {
            return None;
        }

        const nodegraph::Graph& graph = document_.graphs[place->graph];
        if (graph.id == main_.id) {
            return place->node;
        }

        id = graph.ownerNode;
    }

    return None;
}

Result<bool> PlantGraphOpener::IsIntoClosedPin(const nodegraph::GraphEdge& edge,
                                               const nodegraph::GraphNode& node) const noexcept {
    const PlantGraphCatalog& catalog = nodes_.Catalog();
    const PlantNodeType* const type = catalog.Find(node.type);
    if (type == nullptr || type->openInputs == nullptr) {
        return Result<bool>::Success(false);
    }

    auto open = catalog.OpenInputs(allocator_, node);
    if (!open) {
        return Result<bool>::Failure(open.Error());
    }

    for (usize pin = 0; pin < type->inputs.Size(); ++pin) {
        if (catalog.InputKey(node.type, pin) == edge.toPin) {
            return Result<bool>::Success((open.Value() >> pin & 1) == 0);
        }
    }

    return Result<bool>::Success(false);
}

Result<void> PlantGraphOpener::KeepNeeded(nodegraph::Graph& kept) noexcept {
    const Span<const nodegraph::GraphEdge> edges = main_.edges.View();
    Array<bool> isNeeded(allocator_);
    Array<uint32> waiting(allocator_);
    // 노드마다 들어오는 첫 간선과, 간선마다 같은 노드로 들어오는 다음 간선이다.
    Array<uint32> firstEdge(allocator_);
    Array<uint32> nextEdge(allocator_);
    Array<bool> isClosed(allocator_);
    auto sized = isNeeded.TryResize(main_.nodes.Size());
    if (sized) {
        sized = firstEdge.TryResize(main_.nodes.Size());
    }

    if (sized) {
        sized = nextEdge.TryResize(edges.Size());
    }

    if (sized) {
        sized = isClosed.TryResize(edges.Size());
    }

    if (!sized) {
        return sized;
    }

    for (uint32& first : firstEdge) {
        first = None;
    }

    const auto indexOf = [this](Guid id) noexcept {
        const Place* const place = places_.Find(id);
        return place != nullptr && document_.graphs[place->graph].id == main_.id ? place->node
                                                                                 : None;
    };
    for (uint32 edge = 0; edge < edges.Size(); ++edge) {
        if (const uint32 to = indexOf(edges[edge].toNode); to != None) {
            auto closed = IsIntoClosedPin(edges[edge], main_.nodes[to]);
            if (!closed) {
                return Result<void>::Failure(closed.Error());
            }

            isClosed[edge] = closed.Value();
            if (isClosed[edge]) {
                continue;
            }

            nextEdge[edge] = firstEdge[to];
            firstEdge[to] = edge;
        }
    }

    const auto need = [&isNeeded, &waiting](uint32 node) noexcept {
        if (node == None || isNeeded[node]) {
            return Result<void>::Success();
        }

        isNeeded[node] = true;
        return waiting.TryPushBack(node);
    };
    for (const Guid& target : targets_) {
        if (auto added = need(FindOutermost(target)); !added) {
            return added;
        }
    }

    while (!waiting.IsEmpty()) {
        const uint32 node = waiting.TryPopBack().Value();
        for (uint32 edge = firstEdge[node]; edge != None; edge = nextEdge[edge]) {
            if (auto added = need(indexOf(edges[edge].fromNode)); !added) {
                return added;
            }
        }
    }

    kept.id = main_.id;
    kept.role = main_.role;
    for (usize node = 0; node < main_.nodes.Size(); ++node) {
        if (!isNeeded[node]) {
            continue;
        }

        nodegraph::GraphNode copy(allocator_);
        auto added = nodegraph::CloneGraphNode(main_.nodes[node], copy);
        if (added) {
            added = kept.nodes.TryPushBack(Move(copy));
        }

        if (!added) {
            return added;
        }
    }

    for (usize edge = 0; edge < edges.Size(); ++edge) {
        const uint32 to = indexOf(edges[edge].toNode);
        if (to != None && isNeeded[to] && !isClosed[edge]) {
            if (auto added = kept.edges.TryPushBack(edges[edge]); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PlantGraphOpener::Flatten(Array<PlantGraphProblem>& problems) noexcept {
    nodegraph::Graph kept(allocator_);
    if (auto copied = KeepNeeded(kept); !copied) {
        return copied;
    }

    Array<nodegraph::FlattenProblem> found(allocator_);
    auto flattened =
        nodegraph::FlattenCollapsedGraphs(document_, kept, nodes_.Names(), flat_, owners_, found,
                                          nodegraph::FlattenSharedInputs::Link);
    if (!flattened) {
        return Result<void>::Failure(flattened.Error());
    }

    for (const nodegraph::FlattenProblem& problem : found) {
        if (auto added = problems.TryPushBack({.kind = CollapsedProblem(problem.kind),
                                               .node = problem.node,
                                               .graph = problem.graph});
            !added) {
            return added;
        }
    }

    if (!found.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    isFlat_ = flattened.Value();
    return Result<void>::Success();
}

} // namespace rocks::plant
