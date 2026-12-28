#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphCreate.h"

#include "AnimationGraphEditorNodes.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraphTools/AnimationDocumentNodeRegistry.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorBackend/GraphEditing/NewGraphDocument.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

namespace animation_graph_create {

constexpr TextLiteral CreateFailedText =
    Loc("AnimationGraphEditor.Create.Failed", "The animation graph could not be created");

Result<void> Fill(const AssetCreateInitArgs& args, ObjectHandle skeleton,
                  const AnimationDocumentNodeRegistry& nodes) noexcept {
    ObjectRegistry& registry = args.packages.Registry();
    const ObjectAccessContext access = args.packages.Access();
    return WriteObject<AnimationGraph>(
        registry, access, args.object, [&](AnimationGraph& graph) noexcept {
            auto filled =
                FillNewGraphDocument(nodes.Registry(), AnimationGraphDomainName,
                                     NewGraphContent::DefaultNodes, graph.document, graph.layout);
            return filled ? registry.SetReference(access, args.object, graph.skeleton, skeleton)
                          : Move(filled);
        });
}

} // namespace animation_graph_create

SkeletonAssetKind AnimationGraphAssetKind(const ShellExtensions& extensions,
                                          AnimationGraphEditorNodes& nodes) noexcept {
    using namespace animation_graph_create;
    return {
        .type = ObjectTypeIdOf<AnimationGraph>(),
        .defaultName = NewAnimationGraphName,
        .failed = CreateFailedText,
        .fill = SkeletonAssetKind::Fill::CreateLambda(
            [&extensions, &nodes](const AssetCreateInitArgs& args, ObjectHandle skeleton) noexcept {
                auto ready = nodes.Prepare(args.packages.Registry().Names(), extensions.Graphs());
                return ready ? Fill(args, skeleton, nodes.Documents()) : Move(ready);
            })};
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
