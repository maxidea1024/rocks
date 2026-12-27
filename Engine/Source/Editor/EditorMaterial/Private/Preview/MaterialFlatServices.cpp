#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialFlatServices.h"

#include "../EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <PlatformWindow/RemoteSession.h>

namespace rocks::editor {

Result<MaterialFlatServices> MakeShellFlatServices(Allocator& allocator,
                                                   const AssetEditorPreviewArgs& preview,
                                                   const MaterialSettingsOpener* openSettings,
                                                   AssetId material) noexcept {
    MaterialFlatServices services;
    if (preview.scenes != nullptr) {
        auto materials = MakeShellMaterialAccess(allocator, *preview.scenes);
        if (!materials) {
            return Result<MaterialFlatServices>::Failure(materials.Error());
        }

        services.materials = Move(materials.Value());
    }

    if (preview.textures != nullptr) {
        auto textures = MakeShellNodeTextureAccess(allocator, *preview.textures);
        if (!textures) {
            return Result<MaterialFlatServices>::Failure(textures.Error());
        }

        services.textures = Move(textures.Value());
    }

    services.renderer = preview.renderer;
    services.isRealtime = !platform::IsRemoteSession();
    if (openSettings != nullptr && openSettings->IsBound() && preview.settings != nullptr) {
        services.openSettings =
            Delegate<void()>::CreateLambda([openSettings, settings = preview.settings]() noexcept {
                openSettings->Execute(*settings);
            });
    }

    if (!services.CanDraw()) {
        Log::Info(LogEditorMaterial,
                  "The material {Asset} has no preview as a User Interface material: this run "
                  "cannot draw it",
                  material);
    }

    return Result<MaterialFlatServices>::Success(Move(services));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
