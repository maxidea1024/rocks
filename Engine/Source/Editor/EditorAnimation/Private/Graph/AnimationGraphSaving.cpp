#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphSaving.h"

#include "../EditorAnimationLog.h"

#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <AnimationGraphTools/AnimationGraphAssetCompiler.h>
#include <AnimationGraphTools/AnimationGraphReferences.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace animation_graph_saving {

struct Errors {
    usize count = 0;
    const nodegraph::GraphDiagnostic* first = nullptr;
};

Errors FindErrors(const nodegraph::GraphDiagnosticList& diagnostics) noexcept {
    Errors errors;
    for (const nodegraph::GraphDiagnostic& item : diagnostics.items) {
        if (item.severity != nodegraph::GraphDiagnosticSeverity::Error) {
            continue;
        }

        errors.first = errors.first == nullptr ? &item : errors.first;
        ++errors.count;
    }

    return errors;
}

} // namespace animation_graph_saving

Result<void> SaveAnimationGraph(const AssetPreSaveArgs& args,
                                const AnimationDocumentNodeRegistry& nodes,
                                Span<const AnimationGraphAppliedSignature> signatures) noexcept {
    ObjectRegistry& registry = args.packages.Registry();
    const ObjectAccessContext access = args.packages.Access();
    uint64 opens = 0;
    EditorDependencyOpener opener(args.packages, opens);
    AssetDiagnostic failure;
    bool changed = false;
    if (auto synced = SyncAnimationGraphReferences({.registry = &registry,
                                                    .access = access,
                                                    .opener = &opener,
                                                    .catalog = &nodes.Catalog(),
                                                    .nodes = &nodes.Registry(),
                                                    .failure = &failure},
                                                   args.object, changed);
        !synced) {
        Log::Error(LogEditorAnimation,
                   "The references of the animation graph {Asset} could not be updated: "
                   "{Reference} failed ({Error}, {Diagnostic})",
                   args.asset, failure.asset, ErrorCodeName(synced.Error()),
                   AssetDiagnosticName(failure.code));
        return synced;
    }

    Allocator& allocator = registry.ObjectAllocator();
    nodegraph::GraphDiagnosticList diagnostics(allocator);
    auto compiled = UpdateAnimationGraphProgram(registry, access, args.object, nodes, allocator,
                                                diagnostics, {.appliedSignatures = signatures});
    const animation_graph_saving::Errors errors = animation_graph_saving::FindErrors(diagnostics);
    if (errors.count > 0) {
        Log::Warning(
            LogEditorAnimation,
            "The animation graph {Asset} has {Count} errors and cannot play until they are "
            "fixed: {Message}",
            args.asset, errors.count, errors.first->message.View());
        return Result<void>::Success();
    }

    if (!compiled) {
        Log::Error(LogEditorAnimation,
                   "The animation graph {Asset} could not be compiled ({Error})", args.asset,
                   ErrorCodeName(compiled.Error()));
    }

    return compiled;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
