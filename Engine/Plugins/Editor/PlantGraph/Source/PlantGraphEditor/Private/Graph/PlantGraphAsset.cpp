#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantGraphAsset.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorBackend/GraphEditing/NewGraphDocument.h>
#include <Object/ObjectRegistry.h>
#include <PlantGraph/PlantGraph.generated.h>
#include <PlantGraph/PlantGraph.h>
#include <PlantGraphTools/Graph/PlantNodeType.h>

namespace rocks::plant {

namespace {

Result<void> FillDocument(const nodegraph::NodeTypeRegistry& registry,
                          const editor::AssetCreateInitArgs& args) noexcept {
    // 문서의 Name은 패키지 Registry의 pool로 저장된다.
    if (args.packages.Registry().Names() != &registry.Names()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrowed =
        args.packages.Registry().ResolveForWrite<PlantGraph>(args.packages.Access(), args.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto graph = borrowed.Value().Get();
    if (!graph) {
        return Result<void>::Failure(graph.Error());
    }

    return editor::FillNewGraphDocument(registry, PlantGraphDomainName,
                                        editor::NewGraphContent::DefaultNodes,
                                        graph.Value()->document, graph.Value()->layout);
}

} // namespace

editor::GraphBinding BindPlantGraph(nodegraph::NodeTypeRegistry& registry) noexcept {
    return editor::MakeGraphBinding<PlantGraph, &PlantGraph::document, &PlantGraph::layout>(
        registry, "document", "layout");
}

Result<void> FillNewPlantGraph(const nodegraph::NodeTypeRegistry& registry,
                               const editor::AssetCreateInitArgs& args) noexcept {
    auto filled = FillDocument(registry, args);
    if (!filled && args.failure != nullptr) {
        *args.failure = AssetDiagnostic{};
        args.failure->error = filled.Error();
        args.failure->asset = args.asset;
    }

    return filled;
}

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
