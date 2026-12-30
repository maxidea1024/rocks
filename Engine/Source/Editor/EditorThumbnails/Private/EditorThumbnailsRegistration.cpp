#include "EditorThumbnailsRegistration.h"

#include "CurveThumbnail.h"
#include "EditorThumbnailsLog.h"
#include "MaterialMaskThumbnail.h"
#include "PrefabThumbnail.h"
#include "SkeletonSubject.h"
#include "SkeletonThumbnail.h"
#include "SoundThumbnail.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <Core/Containers/Span.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <CurveAssets/ColorCurveAsset.generated.h>
#include <CurveAssets/ColorCurveAsset.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <CurveAssets/VectorCurveAsset.generated.h>
#include <CurveAssets/VectorCurveAsset.h>
#include <Object/NativeClass.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabAsset.h>

namespace rocks::editor {

namespace {

// kind는 실패 로그에 넣는 이름이다.
Result<void> RegisterThumbnailKind(ShellExtensions& extensions, Span<const TypeId> types,
                                   StringView kind, AssetThumbnailExtension&& extension,
                                   ShellExtensionToken& token) noexcept {
    auto registered = extensions.RegisterAssetThumbnail(types, Move(extension));
    if (!registered) {
        Log::Error(LogEditorThumbnails, "The {Kind} thumbnails could not be registered ({Error})",
                   kind, ErrorCodeName(registered.Error()));
        return Result<void>::Failure(registered.Error());
    }

    token = Move(registered.Value());
    return Result<void>::Success();
}

} // namespace

Result<void> EditorThumbnailsRegistration::Register(ShellExtensions& extensions,
                                                    const ModuleLease& lease) noexcept {
    if (curves_.IsActive()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const TypeId curves[] = {ObjectTypeIdOf<FloatCurveAsset>(), ObjectTypeIdOf<VectorCurveAsset>(),
                             ObjectTypeIdOf<ColorCurveAsset>()};
    const TypeId sounds[] = {ObjectTypeIdOf<SoundClip>()};
    const TypeId skeletons[] = {ObjectTypeIdOf<Skeleton>()};
    const TypeId clips[] = {ObjectTypeIdOf<AnimationClip>()};
    const TypeId prefabs[] = {ObjectTypeIdOf<PrefabAsset>()};
    const TypeId masks[] = {ObjectTypeIdOf<PhysicalMaterialMask>()};
    Result<void> registered = RegisterThumbnailKind(
        extensions, curves, "curve",
        {.make = AssetThumbnailMaker::CreateLambda(
             [](const AssetThumbnailArgs& args) noexcept { return MakeCurveThumbnail(args); }),
         .version = CurveThumbnailVersion,
         .lease = lease},
        curves_);
    if (registered) {
        registered = RegisterThumbnailKind(
            extensions, sounds, "sound",
            {.make = AssetThumbnailMaker::CreateLambda(
                 [](const AssetThumbnailArgs& args) noexcept { return MakeSoundThumbnail(args); }),
             .version = SoundThumbnailVersion,
             .lease = lease},
            sounds_);
    }

    if (registered) {
        registered = RegisterThumbnailKind(
            extensions, skeletons, "skeleton",
            {.make = AssetThumbnailMaker::CreateLambda([](const AssetThumbnailArgs& args) noexcept {
                 return MakeSkeletonThumbnail(args);
             }),
             .findSubject = AssetThumbnailSubjectFinder::CreateLambda(
                 [](const AssetIndex& index, AssetId asset) noexcept {
                     return FindSkeletonMesh(index, asset);
                 }),
             .version = SkeletonThumbnailVersion,
             .lease = lease},
            skeletons_);
    }

    if (registered) {
        registered = RegisterThumbnailKind(
            extensions, clips, "animation",
            {.make = AssetThumbnailMaker::CreateLambda([](const AssetThumbnailArgs& args) noexcept {
                 return MakeAnimationThumbnail(args);
             }),
             .findSubject = AssetThumbnailSubjectFinder::CreateLambda(
                 [](const AssetIndex& index, AssetId asset) noexcept {
                     return FindClipMesh(index, asset);
                 }),
             .version = AnimationThumbnailVersion,
             .lease = lease},
            clips_);
    }

    if (registered) {
        registered = RegisterThumbnailKind(
            extensions, prefabs, "prefab",
            {.make = AssetThumbnailMaker::CreateLambda(
                 [](const AssetThumbnailArgs& args) noexcept { return MakePrefabThumbnail(args); }),
             .followsSoftDependencies = true,
             .version = PrefabThumbnailVersion,
             .lease = lease},
            prefabs_);
    }

    if (registered) {
        registered = RegisterThumbnailKind(
            extensions, masks, "physical material mask",
            {.make = AssetThumbnailMaker::CreateLambda([](const AssetThumbnailArgs& args) noexcept {
                 return MakeMaterialMaskThumbnail(args);
             }),
             .version = MaterialMaskThumbnailVersion,
             .lease = lease},
            masks_);
    }

    if (!registered) {
        Release();
    }

    return registered;
}

void EditorThumbnailsRegistration::Release() noexcept {
    masks_.Reset();
    prefabs_.Reset();
    clips_.Reset();
    skeletons_.Reset();
    sounds_.Reset();
    curves_.Reset();
}

} // namespace rocks::editor
