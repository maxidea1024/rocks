#include "PlantGraphOpener.h"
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
                                   Span<const Guid> targets, Array<PlantGraphProblem>& problems,
                                   PlantMeshSource* meshes, PlantSurfaceSource* surfaces) noexcept {
    steps_.Clear();
    targets_.Clear();
    Array<PlantGraphProblem> found(allocator_);
    const nodegraph::Graph* const graph = FindMainPlantGraph(document);
    if (graph == nullptr || document.domain != nodes.Catalog().Domain()) {
        auto added = problems.TryPushBack({.kind = PlantGraphProblemKind::BadDocument});
        return Result<void>::Failure(added ? ErrorCode::InvalidArgument : added.Error());
    }

    PlantGraphOpener opener(allocator_, nodes, document, *graph);
    if (auto opened = opener.Run(targets, problems); !opened) {
        return opened;
    }

    PlantPlanBuilder builder({allocator_, nodes, objects, access, opener.Opened(), opener.Owners(),
                              found, meshes, surfaces});
    auto built = builder.Run(opener.Targets(), steps_, targets_);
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
