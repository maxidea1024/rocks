#include "EditorThumbnailsRegistration.h"

#include "CurveThumbnail.h"
#include "EditorThumbnailsLog.h"
#include "SoundThumbnail.h"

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

namespace rocks::editor {

Result<void> EditorThumbnailsRegistration::Register(ShellExtensions& extensions,
                                                    const ModuleLease& lease) noexcept {
    if (curves_.IsActive()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    const TypeId curves[] = {ObjectTypeIdOf<FloatCurveAsset>(), ObjectTypeIdOf<VectorCurveAsset>(),
                             ObjectTypeIdOf<ColorCurveAsset>()};
    const TypeId sounds[] = {ObjectTypeIdOf<SoundClip>()};
    auto registeredCurves = extensions.RegisterAssetThumbnail(
        Span<const TypeId>(curves),
        {.make = AssetThumbnailMaker::CreateLambda(
             [](const AssetThumbnailArgs& args) noexcept { return MakeCurveThumbnail(args); }),
         .version = CurveThumbnailVersion,
         .lease = lease});
    if (!registeredCurves) {
        Log::Error(LogEditorThumbnails, "The curve thumbnails could not be registered ({Error})",
                   ErrorCodeName(registeredCurves.Error()));
        return Result<void>::Failure(registeredCurves.Error());
    }

    // 실패로 나가면 앞의 등록도 놓인다.
    auto registeredSounds = extensions.RegisterAssetThumbnail(
        Span<const TypeId>(sounds),
        {.make = AssetThumbnailMaker::CreateLambda(
             [](const AssetThumbnailArgs& args) noexcept { return MakeSoundThumbnail(args); }),
         .version = SoundThumbnailVersion,
         .lease = lease});
    if (!registeredSounds) {
        Log::Error(LogEditorThumbnails, "The sound thumbnails could not be registered ({Error})",
                   ErrorCodeName(registeredSounds.Error()));
        return Result<void>::Failure(registeredSounds.Error());
    }

    curves_ = Move(registeredCurves.Value());
    sounds_ = Move(registeredSounds.Value());
    return Result<void>::Success();
}

void EditorThumbnailsRegistration::Release() noexcept {
    sounds_.Reset();
    curves_.Reset();
}

} // namespace rocks::editor
