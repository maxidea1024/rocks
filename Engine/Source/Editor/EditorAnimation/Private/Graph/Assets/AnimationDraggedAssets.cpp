#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationDraggedAssets.h"

#include "../../AnimationClipFacts.h"
#include "../../AssetObject.h"
#include "../../EditorAnimationLog.h"
#include "../AnimationGraphAssetMatch.h"
#include "../AnimationGraphSignatures.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace animation_dragged_assets {

constexpr TextLiteral FolderText =
    Loc("AnimationGraphEditor.AssetDrop.Folder", "Folders cannot be placed in an animation graph");
constexpr TextLiteral UnreadableText =
    Loc("AnimationGraphEditor.AssetDrop.UnreadableAsset", "{Name} could not be read",
        {.note = "The dragged asset cannot be placed in the graph."});
constexpr TextLiteral NoMemoryText =
    Loc("AnimationGraphEditor.AssetDrop.UnreadableAssets", "The dragged assets could not be read");

// type이 T이거나 그 자식인지다.
template <class T>
bool IsType(TypeRegistry& types, TypeId type) noexcept {
    const auto derived = types.IsA(type, ObjectTypeIdOf<T>());
    return derived && derived.Value();
}

// 열린 blend의 표본이 메시 공간 가산인지다. 표본은 모두 같은 종류라 처음 읽히는 것을 본다.
bool HasMeshAdditiveSamples(EditorPackageSet& packages, const AnimationBlend& blend) noexcept {
    for (const ObjectHandle clip : blend.clips.View()) {
        AnimationClipFacts facts;
        if (!clip.IsNull() && ReadAnimationClipFacts(packages, clip, facts)) {
            return facts.additiveType == AdditiveType::MeshSpaceRotation;
        }
    }

    return false;
}

} // namespace animation_dragged_assets

Optional<bool> IsMeshAdditiveBlend(EditorPackageSet& packages, AssetId blend) noexcept {
    const auto object = OpenAssetObject(packages, blend);
    Optional<bool> found;
    if (object) {
        (void)ReadObject<AnimationBlend>(
            packages.Registry(), packages.Access(), object.Value(),
            [&](const AnimationBlend& value) noexcept {
                found = animation_dragged_assets::HasMeshAdditiveSamples(packages, value);
                return Result<void>::Success();
            });
    }

    return found;
}

void AnimationDraggedAssets::Clear() noexcept {
    items_.Clear();
    refusal_ = {};
}

void AnimationDraggedAssets::Read(const Sources& sources, const AssetDragOperation& drag,
                                  Purpose purpose) noexcept {
    using namespace animation_dragged_assets;
    Clear();
    // 여럿을 열고 나서 거절하지 않는다.
    for (const AssetDragItem& item : drag.Items()) {
        if (item.asset.IsNull()) {
            refusal_ = Text(FolderText);
            return;
        }
    }

    for (const AssetDragItem& item : drag.Items()) {
        if (auto read = ReadItem(sources, item, purpose); !read) {
            Log::Warning(LogEditorAnimation, "The dragged assets could not be listed ({Error})",
                         ErrorCodeName(read.Error()));
            refusal_ = Text(NoMemoryText);
        }

        if (!refusal_.IsEmpty()) {
            return;
        }
    }
}

Result<void> AnimationDraggedAssets::ReadItem(const Sources& sources, const AssetDragItem& dragged,
                                              Purpose purpose) noexcept {
    using namespace animation_dragged_assets;
    TypeRegistry& types = sources.packages->Registry().Types();
    AnimationDraggedAsset item(allocator_);
    item.asset = dragged.asset;
    item.type = dragged.type;
    item.isComposition = IsType<AnimationComposition>(types, dragged.type);
    item.kind = IsType<AnimationClip>(types, dragged.type)    ? AnimationDroppedKind::Clip
                : IsType<AnimationBlend>(types, dragged.type) ? AnimationDroppedKind::Blend
                : IsType<AnimationGraph>(types, dragged.type) ? AnimationDroppedKind::Graph
                                                              : AnimationDroppedKind::Other;
    const auto path = ParseLogicalPath(allocator_, dragged.path);
    if (auto named = item.name.TryAppend(path ? path.Value().Name() : dragged.path); !named) {
        return named;
    }

    if (const auto opened = OpenItem(sources, purpose, item); !opened) {
        Log::Warning(LogEditorAnimation, "The dragged asset {Path} could not be read ({Error})",
                     dragged.path, ErrorCodeName(opened.Error()));
        refusal_ = UnreadableText.Format({{"Name", Text::FromValue(item.name.View())}});
        return Result<void>::Success();
    }

    // 색인은 저장된 관계만 안다. 서명은 저장하지 않은 편집도 본다.
    if (item.signature.recursive) {
        refusal_ = Text(AnimationGraphRecursiveCallText);
        return Result<void>::Success();
    }

    return items_.TryPushBack(Move(item));
}

Result<void> AnimationDraggedAssets::OpenItem(const Sources& sources, Purpose purpose,
                                              AnimationDraggedAsset& item) noexcept {
    EditorPackageSet& packages = *sources.packages;
    if (item.kind == AnimationDroppedKind::Other ||
        (item.kind == AnimationDroppedKind::Clip && purpose == Purpose::Judge)) {
        return Result<void>::Success();
    }

    const auto object = OpenAssetObject(packages, item.asset);
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    if (item.kind == AnimationDroppedKind::Clip) {
        return ReadObject<AnimationClip>(packages.Registry(), packages.Access(), object.Value(),
                                         [&](const AnimationClip& clip) noexcept {
                                             item.loop = clip.loop;
                                             return Result<void>::Success();
                                         });
    }

    if (item.kind == AnimationDroppedKind::Blend) {
        return ReadObject<AnimationBlend>(
            packages.Registry(), packages.Access(), object.Value(),
            [&](const AnimationBlend& blend) noexcept {
                item.loop = blend.loop;
                item.kind = animation_dragged_assets::HasMeshAdditiveSamples(packages, blend)
                                ? AnimationDroppedKind::MeshAdditiveBlend
                                : AnimationDroppedKind::Blend;
                return Result<void>::Success();
            });
    }

    // 자기 자신의 서명은 읽을 것이 없다. 부르는 관계의 판정이 거절한다.
    return item.asset == sources.graph
               ? Result<void>::Success()
               : sources.signatures->Resolve(packages, item.asset, sources.graph, *sources.nodes,
                                             item.signature);
}

Result<void> AnimationDraggedAssets::Collect(Array<AnimationDroppedAsset>& out) const noexcept {
    for (const AnimationDraggedAsset& item : items_) {
        AnimationDroppedAsset asset;
        asset.kind = item.kind;
        asset.asset = item.asset;
        asset.type = item.type;
        asset.name = item.name.View();
        asset.loop = item.loop;
        asset.signature = item.kind == AnimationDroppedKind::Graph ? &item.signature : nullptr;
        if (auto added = out.TryPushBack(asset); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
