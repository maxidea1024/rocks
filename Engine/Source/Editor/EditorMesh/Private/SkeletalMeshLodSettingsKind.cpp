#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshLodSettingsKind.h"

#include "EditorMeshLog.h"

#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetCategory.h>
#include <EditorFramework/Shell/AssetCreateArgs.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.h>
#include <MeshTools/SkeletalMeshLodPreset.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

namespace skeletal_mesh_lod_settings_kind_file {

constexpr TextLiteral KindText =
    Loc("AssetKind.SkeletalMeshLodSettings", "Skeletal Mesh LOD Settings");
constexpr TextLiteral CreateFailedText =
    Loc("MeshEditor.LodSettingsCreateFailed", "{Name} could not be created");

// 새 에셋에 기본값을 쓴다(AssetCreateInitializer).
Result<void> WriteDefaults(const AssetCreateInitArgs& args) noexcept {
    auto borrowed = args.packages.Registry().ResolveForWrite<SkeletalMeshLodSettings>(
        args.packages.Access(), args.object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto settings = borrowed.Value().Get();
    return settings ? MakeDefaultSkeletalMeshLodPresets(*settings.Value())
                    : Result<void>::Failure(settings.Error());
}

Result<AssetId> CreateAsset(Allocator& allocator, const ShellExtensions& extensions,
                            EditorNotifications* notifications,
                            const AssetCreateArgs& args) noexcept {
    EditorAssetSession* session = extensions.AssetSession();
    if (session == nullptr || !session->IsOpen()) {
        Log::Error(LogEditorMesh,
                   "'{Path}' could not be created without an open editor asset session", args.path);
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    AssetOperationReport report(allocator);
    const auto init = AssetCreateInitializer::CreateLambda(
        [](const AssetCreateInitArgs& made) noexcept { return WriteDefaults(made); });
    const Result<void> created = session->CreateAsset(args.path, args.type, init, report);
    if (created) {
        return Result<AssetId>::Success(report.id);
    }

    Log::Error(LogEditorMesh, "'{Path}' could not be created ({Error}, {Diagnostic})", args.path,
               ErrorCodeName(created.Error()), AssetDiagnosticName(report.diagnostic.code));
    if (notifications != nullptr) {
        ui::NotificationInfo info(allocator);
        info.text = Text::Format(CreateFailedText, {{"Name", Text::FromValue(args.path)}});
        info.subText = Text::FromValue(ErrorCodeName(created.Error()));
        info.defaultState = ui::NotificationCompletionState::Fail;
        (void)notifications->AddShowLogLink(info);
        (void)notifications->Add(Move(info));
    }

    return Result<AssetId>::Failure(created.Error());
}

} // namespace skeletal_mesh_lod_settings_kind_file

} // namespace

using namespace skeletal_mesh_lod_settings_kind_file;

Result<AssetKindToken> RegisterSkeletalMeshLodSettingsKind(Allocator& allocator,
                                                           ShellExtensions& extensions,
                                                           AssetKindRegistry& kinds,
                                                           EditorNotifications* notifications,
                                                           const ModuleLease& lease) noexcept {
    auto registered = kinds.Register(
        {.type = ObjectTypeIdOf<SkeletalMeshLodSettings>(),
         .displayName = Text(KindText),
         .icon = ui::VectorImageKey::FromPath("AssetBrowser/DataAsset"),
         .tint = ui::ThemeSlot::AccentPink,
         .categories = AssetCategoryBit(AssetCategory::Animation),
         .open = {},
         .create = AssetCreator::CreateLambda(
             [&allocator, &extensions, notifications](const AssetCreateArgs& args) noexcept {
                 return CreateAsset(allocator, extensions, notifications, args);
             }),
         .lease = lease});
    if (!registered) {
        Log::Error(LogEditorMesh,
                   "The skeletal mesh LOD settings asset kind could not be registered ({Error})",
                   ErrorCodeName(registered.Error()));
    }

    return registered;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
