#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlantAssetCreation.h"

#include "../PlantGraphEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::plant {

namespace {

constexpr TextLiteral CreateFailedText =
    Loc("PlantGraphEditor.CreateFailed", "{Name} could not be created");

} // namespace

Result<AssetId> CreatePlantAsset(Allocator& allocator, editor::ShellExtensions* extensions,
                                 editor::EditorNotifications* notifications,
                                 const editor::AssetCreateArgs& args,
                                 const editor::AssetCreateInitializer& init) noexcept {
    editor::EditorAssetSession* const session =
        extensions != nullptr ? extensions->AssetSession() : nullptr;
    if (session == nullptr || !session->IsOpen()) {
        Log::Error(LogPlantGraphEditor,
                   "'{Path}' could not be created without an open editor asset session", args.path);
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    editor::AssetOperationReport report(allocator);
    const Result<void> created = session->CreateAsset(args.path, args.type, init, report);
    if (created) {
        return Result<AssetId>::Success(report.id);
    }

    Log::Error(LogPlantGraphEditor, "'{Path}' could not be created ({Error}, {Diagnostic})",
               args.path, ErrorCodeName(created.Error()),
               AssetDiagnosticName(report.diagnostic.code));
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

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
