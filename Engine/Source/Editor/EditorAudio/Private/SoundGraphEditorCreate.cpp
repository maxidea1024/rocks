#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SoundGraphEditorCreate.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <EditorBackend/GraphEditing/NewGraphDocument.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <SoundGraph/SoundGraph.generated.h>
#include <SoundGraph/SoundGraph.h>
#include <SoundGraph/SoundGraphPatch.generated.h>
#include <SoundGraph/SoundGraphPatch.h>
#include <SoundGraphTools/SoundDocumentNodeType.h>

namespace rocks::editor {

namespace {

template <class T>
Result<void> FillNewGraphOf(const nodegraph::NodeTypeRegistry& registry, NewGraphContent content,
                            const AssetCreateInitArgs& args) noexcept {
    auto borrowed =
        args.packages.Registry().ResolveForWrite<T>(args.packages.Access(), args.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto graph = borrowed.Value().Get();
    if (!graph) {
        return Result<void>::Failure(graph.Error());
    }

    return FillNewGraphDocument(registry, soundgraph::SoundGraphDomainName, content,
                                graph.Value()->document, graph.Value()->layout);
}

} // namespace

Result<void> FillNewSoundGraph(const nodegraph::NodeTypeRegistry& registry, TypeId type,
                               const AssetCreateInitArgs& args) noexcept {
    Result<void> filled = Result<void>::Failure(ErrorCode::InvalidArgument);
    // 문서의 Name은 패키지 Registry의 pool로 저장된다.
    if (args.packages.Registry().Names() == &registry.Names()) {
        if (type == ObjectTypeIdOf<SoundGraph>()) {
            filled = FillNewGraphOf<SoundGraph>(registry, NewGraphContent::DefaultNodes, args);
        } else if (type == ObjectTypeIdOf<SoundGraphPatch>()) {
            filled = FillNewGraphOf<SoundGraphPatch>(registry, NewGraphContent::Empty, args);
        }
    }

    if (!filled && args.failure != nullptr) {
        *args.failure = AssetDiagnostic{};
        args.failure->error = filled.Error();
        args.failure->asset = args.asset;
    }

    return filled;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
