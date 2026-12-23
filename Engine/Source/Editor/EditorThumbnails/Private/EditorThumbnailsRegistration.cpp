#include "EditorThumbnailsRegistration.h"

#include "CurveThumbnail.h"
#include "EditorThumbnailsLog.h"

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

    const TypeId types[] = {ObjectTypeIdOf<FloatCurveAsset>(), ObjectTypeIdOf<VectorCurveAsset>(),
                            ObjectTypeIdOf<ColorCurveAsset>()};
    auto registered = extensions.RegisterAssetThumbnail(
        Span<const TypeId>(types),
        {.make = AssetThumbnailMaker::CreateLambda(
             [](const AssetThumbnailArgs& args) noexcept { return MakeCurveThumbnail(args); }),
         .version = CurveThumbnailVersion,
         .lease = lease});
    if (!registered) {
        Log::Error(LogEditorThumbnails, "The curve thumbnails could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
        return Result<void>::Failure(registered.Error());
    }

    curves_ = Move(registered.Value());
    return Result<void>::Success();
}

void EditorThumbnailsRegistration::Release() noexcept {
    curves_.Reset();
}

} // namespace rocks::editor
