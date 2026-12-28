#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationBlendCreate.h"

#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Localization/Loc.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

namespace animation_blend_create {

constexpr TextLiteral CreateFailedText =
    Loc("AnimationBlendEditor.Create.Failed", "The animation blend could not be created");

Result<void> FillBlend(const AssetCreateInitArgs& args, ObjectHandle skeleton,
                       uint32 axisCount) noexcept {
    ObjectRegistry& registry = args.packages.Registry();
    const ObjectAccessContext access = args.packages.Access();
    return WriteObject<AnimationBlend>(
        registry, access, args.object, [&](AnimationBlend& blend) noexcept {
            auto ready = InitializeAnimationBlend(blend, axisCount);
            return ready ? registry.SetReference(access, args.object, blend.skeleton, skeleton)
                         : Move(ready);
        });
}

SkeletonAssetKind BlendKind(uint32 axisCount) noexcept {
    return {.type = ObjectTypeIdOf<AnimationBlend>(),
            .defaultName = NewAnimationBlendName(axisCount),
            .failed = CreateFailedText,
            .fill = SkeletonAssetKind::Fill::CreateLambda(
                [axisCount](const AssetCreateInitArgs& args, ObjectHandle skeleton) noexcept {
                    return FillBlend(args, skeleton, axisCount);
                })};
}

} // namespace animation_blend_create

void BeginAnimationBlendCreate(const SkeletonAssetCreateServices& services,
                               const AssetCreationStart& start, uint32 axisCount) noexcept {
    BeginSkeletonAssetCreate(services, start, animation_blend_create::BlendKind(axisCount));
}

Result<AssetId> CreateAnimationBlend(const SkeletonAssetCreateServices& services,
                                     const AssetCreateArgs& args, AssetId skeleton,
                                     uint32 axisCount) noexcept {
    return CreateSkeletonAsset(services, args, skeleton,
                               animation_blend_create::BlendKind(axisCount));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
