#include "PlantPlanBuilder.h"

#include <PlantGraphTools/Graph/PlantGraphPlan.h>

// 문서에서 읽어 둔 계산의 차례다(Docs/Design/Foliage 15.5절).
namespace rocks::plant {

namespace {

const nodegraph::Graph* FindMainPlantGraph(const nodegraph::GraphDocument& document) noexcept {
    for (const nodegraph::Graph& graph : document.graphs) {
        if (graph.id == document.mainGraph) {
            return &graph;
        }
    }

    return nullptr;
}

} // namespace

PlantGraphPlan::PlantGraphPlan(Allocator& allocator) noexcept
    : allocator_(allocator), steps_(allocator), targets_(allocator) {
}

Result<void> PlantGraphPlan::Build(const PlantGraphNodeRegistry& nodes, ObjectRegistry& objects,
                                   const ObjectAccessContext& access,
                                   const nodegraph::GraphDocument& document,
                                   Span<const Guid> targets,
                                   Array<PlantGraphProblem>& problems) noexcept {
    steps_.Clear();
    targets_.Clear();
    Array<PlantGraphProblem> found(allocator_);
    // 문제 하나를 알리고 그만둔다.
    const auto fail = [&problems](const PlantGraphProblem& problem) noexcept {
        auto added = problems.TryPushBack(problem);
        return Result<void>::Failure(added ? ErrorCode::InvalidArgument : added.Error());
    };
    const nodegraph::Graph* graph = FindMainPlantGraph(document);
    if (graph == nullptr || document.domain != nodes.Catalog().Domain()) {
        return fail({.kind = PlantGraphProblemKind::BadDocument});
    }

    nodegraph::Graph flat(allocator_);
    Array<nodegraph::FlattenedNodeOwner> owners(allocator_);
    nodegraph::FlattenProblem flattenProblem;
    auto flattened = nodegraph::FlattenCollapsedGraphs(document, *graph, nodes.Names(), flat,
                                                       owners, flattenProblem);
    if (!flattened) {
        return Result<void>::Failure(flattened.Error());
    }

    if (flattenProblem.kind != nodegraph::FlattenProblemKind::None) {
        return fail({.kind = PlantGraphProblemKind::BadCollapsedNode,
                     .node = flattenProblem.node,
                     .graph = graph->id});
    }

    if (flattened.Value()) {
        graph = &flat;
    }

    PlantPlanBuilder builder({allocator_, nodes, objects, access, *graph, owners.View(), found});
    auto built = builder.Run(targets, steps_, targets_);
    if (built && found.IsEmpty()) {
        return built;
    }

    steps_.Clear();
    targets_.Clear();
    if (!built) {
        return built;
    }

    auto added = problems.TryAppend(found.View());
    return Result<void>::Failure(added ? ErrorCode::InvalidArgument : added.Error());
}

} // namespace rocks::plant
