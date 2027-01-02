#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TextureGraphAsset.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorBackend/GraphEditing/NewGraphDocument.h>
#include <Object/ObjectRegistry.h>
#include <TextureGraph/TextureGraph.generated.h>
#include <TextureGraph/TextureGraph.h>
#include <TextureGraphTools/TextureNodeType.h>

namespace rocks::editor {

namespace {

Result<void> FillDocument(const nodegraph::NodeTypeRegistry& registry,
                          const AssetCreateInitArgs& args) noexcept {
    // 문서의 Name은 패키지 Registry의 pool로 저장된다.
    if (args.packages.Registry().Names() != &registry.Names()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto borrowed =
        args.packages.Registry().ResolveForWrite<TextureGraph>(args.packages.Access(), args.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto graph = borrowed.Value().Get();
    if (!graph) {
        return Result<void>::Failure(graph.Error());
    }

    return FillNewGraphDocument(registry, texturegraph::TextureGraphDomainName,
                                NewGraphContent::DefaultNodes, graph.Value()->document,
                                graph.Value()->layout);
}

} // namespace

GraphBinding BindTextureGraph(nodegraph::NodeTypeRegistry& registry) noexcept {
    return MakeGraphBinding<TextureGraph, &TextureGraph::document, &TextureGraph::layout>(
        registry, "document", "layout");
}

Result<void> FillNewTextureGraph(const nodegraph::NodeTypeRegistry& registry,
                                 const AssetCreateInitArgs& args) noexcept {
    auto filled = FillDocument(registry, args);
    if (!filled && args.failure != nullptr) {
        *args.failure = AssetDiagnostic{};
        args.failure->error = filled.Error();
        args.failure->asset = args.asset;
    }

    return filled;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
