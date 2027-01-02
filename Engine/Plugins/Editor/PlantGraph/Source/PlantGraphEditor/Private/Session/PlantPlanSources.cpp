#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantPlanSources.h"

#include "PlantNodeOutputs.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphNodeRegistry.h>
#include <PlantGraphTools/Graph/PlantGraphPlan.h>

namespace rocks::plant {

PlantPlanSources::PlantPlanSources(Allocator& allocator, editor::EditorAssetSession& session,
                                   WorkerScheduler* scheduler) noexcept
    : allocator_(allocator), session_(session), meshes_(allocator, session.Packages(), scheduler),
      surfaces_(allocator, session.Packages()), graphs_(allocator, session.Packages()),
      resolved_(allocator), revision_(session.Revision()) {
}

Result<void> PlantPlanSources::OpenSubgraphs(const PlantGraphNodeRegistry& nodes, AssetId self,
                                             Array<PlantGraphProblem>& problems) noexcept {
    EditorPackageSet& packages = session_.Packages();
    return resolved_.OpenSubgraphs(nodes, packages.Registry(), packages.Access(), self, graphs_,
                                   problems);
}

Result<Guid> PlantPlanSources::FindShown(const PlantGraphNodeRegistry& nodes, const Guid& target,
                                         Name output) noexcept {
    using Shown = Result<Guid>;
    const nodegraph::GraphReadView view(resolved_.Document(), nodes.Registry());
    for (const nodegraph::Graph& graph : resolved_.Document().graphs) {
        const nodegraph::GraphNode* const node = view.FindNode(graph, target);
        if (node == nullptr) {
            continue;
        }

        // 다른 종류의 출력은 하나뿐이다.
        if (!nodes.Registry().IsCollapsed(node->type)) {
            return Shown::Success(target);
        }

        PlantNodeOutputs outputs(allocator_);
        if (auto listed = ListPlantNodeOutputs(nodes, resolved_.Document(), graph, *node, outputs);
            !listed) {
            return Shown::Failure(listed.Error());
        }

        const Name pin = outputs.Choose(output);
        return pin.IsNone() ? Shown::Success(target) : resolved_.AddPeek(nodes, target, pin);
    }

    return Shown::Success(target);
}

Result<void> PlantPlanSources::Plan(const PlantGraphNodeRegistry& nodes, const Guid& target,
                                    Name output, PlantGraphPlan& plan,
                                    Array<PlantGraphProblem>& problems) noexcept {
    const auto shown = FindShown(nodes, target, output);
    if (!shown) {
        return Result<void>::Failure(shown.Error());
    }

    EditorPackageSet& packages = session_.Packages();
    const usize first = problems.Size();
    auto built = plan.Build(nodes, packages.Registry(), packages.Access(), resolved_.Document(),
                            Span<const Guid>(&shown.Value(), 1), problems, &meshes_, &surfaces_);
    // 출력을 보려고 더한 노드는 캔버스에 없다.
    for (usize at = first; at < problems.Size(); ++at) {
        if (problems[at].node == shown.Value()) {
            problems[at].node = target;
        }
    }

    return built;
}

bool PlantPlanSources::DropChanged(Span<const PlantGraphProblem> problems) noexcept {
    bool isStale = meshes_.DropChanged();
    isStale = surfaces_.DropChanged() || isStale;
    isStale = graphs_.DropChanged() || isStale;
    if (revision_ == session_.Revision()) {
        return isStale;
    }

    revision_ = session_.Revision();
    // 없던 에셋이 생겼을 수 있다.
    for (PlantGraphProblem problem : problems) {
        // 펼치지 못한 Subgraph는 UnknownNode로 온다.
        resolved_.Origins().Explain(problem);
        isStale = isStale || problem.kind == PlantGraphProblemKind::BadMesh ||
                  problem.kind == PlantGraphProblemKind::BadSurface ||
                  problem.kind == PlantGraphProblemKind::BadSubgraph;
    }

    return isStale;
}

void PlantPlanSources::Clear() noexcept {
    meshes_.Clear();
    surfaces_.Clear();
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
