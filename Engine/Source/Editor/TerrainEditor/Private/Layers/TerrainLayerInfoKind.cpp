#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainLayerInfoAssets.h"
#include "TerrainLayerInfoKind.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Panels/PanelRegistry.h>
#include <EditorFramework/Shell/AssetCreateSections.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSettings.generated.h>
#include <Terrain/TerrainSettings.h>
#include <UiCore/ThemeColors.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks {

namespace {

constexpr TextLiteral LayerInfoKindText = Loc("AssetKind.TerrainLayerInfo", "Terrain Layer Info");
constexpr TextLiteral LayerInfoFailedText =
    Loc("TerrainEditor.LayerInfoCreateFailed", "{Name} could not be created");

const TerrainSettings* LayerInfoSettings(const editor::ShellExtensions& extensions) noexcept {
    const editor::PanelServices* const services = extensions.Services();
    return services == nullptr || services->settings == nullptr
               ? nullptr
               : static_cast<const TerrainSettings*>(
                     services->settings->FindSettings(GeneratedType<TerrainSettings>::Id()));
}

// path의 마지막 이름이다.
StringView LayerInfoAssetName(StringView path) noexcept {
    usize start = path.ByteCount();
    while (start > 0 && path.Data()[start - 1] != '/') {
        --start;
    }

    return path.SliceBytes(start, path.ByteCount() - start);
}

} // namespace

Result<AssetId> TerrainLayerInfoKind::Create(editor::EditorAssetSession& session,
                                             const TerrainSettings* settings,
                                             const editor::AssetCreateArgs& args) noexcept {
    String path(TerrainAllocator());
    editor::AssetOperationReport report(TerrainAllocator());
    const Result<void> chosen = args.choice == editor::AssetNameChoice::Exact
                                    ? path.TryAssign(args.path)
                                    : session.FindFreePath(args.path, {}, path, report);
    if (!chosen) {
        Log::Error(LogTerrainEditor, "The layer info {Path} has no usable name: {Error}", args.path,
                   ErrorCodeName(chosen.Error()));
        return Result<AssetId>::Failure(chosen.Error());
    }

    return TerrainLayerInfoAssets(session, settings)
        .CreateAt(LayerInfoAssetName(path.View()), path.View());
}

Result<void> TerrainLayerInfoKind::Register(editor::AssetKindRegistry& kinds,
                                            editor::ShellExtensions& extensions,
                                            editor::EditorNotifications& notifications,
                                            const ModuleLease& lease) noexcept {
    const auto create = [&extensions,
                         &notifications](const editor::AssetCreateArgs& args) noexcept {
        editor::EditorAssetSession* const session = extensions.AssetSession();
        auto made = session != nullptr && session->IsOpen()
                        ? Create(*session, LayerInfoSettings(extensions), args)
                        : Result<AssetId>::Failure(ErrorCode::NotReady);
        if (!made) {
            ui::NotificationInfo info(TerrainAllocator());
            info.text = Text::Format(LayerInfoFailedText, {{"Name", Text::FromValue(args.path)}});
            info.subText = Text::FromValue(ErrorCodeName(made.Error()));
            info.defaultState = ui::NotificationCompletionState::Fail;
            (void)notifications.AddShowLogLink(info);
            (void)notifications.Add(Move(info));
        }

        return made;
    };
    auto token =
        kinds.Register({.type = GeneratedType<TerrainLayerInfo>::Id(),
                        .displayName = Text(LayerInfoKindText),
                        .icon = ui::VectorImageKey::FromPath("AssetBrowser/Landscape"),
                        .tint = ui::ThemeSlot::AccentBlue,
                        .categories = editor::AssetCategoryBit(editor::AssetCategory::Misc),
                        .create = editor::AssetCreator::CreateLambda(create),
                        .createSection = Text(editor::asset_create_sections::Other),
                        .lease = lease});
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    token_ = Move(token.Value());
    return Result<void>::Success();
}

void TerrainLayerInfoKind::Release() noexcept {
    token_.Reset();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
