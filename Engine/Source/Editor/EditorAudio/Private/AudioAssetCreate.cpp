#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AudioAssetCreate.h"

#include "EditorAudioLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral CreateFailedText =
    Loc("AudioEditor.CreateFailed", "{Name} could not be created");

} // namespace

Result<AssetId> CreateAudioAsset(Allocator& allocator, const ShellExtensions& extensions,
                                 EditorNotifications& notifications, const AssetCreateArgs& args,
                                 const AssetCreateInitializer& init) noexcept {
    EditorAssetSession* session = extensions.AssetSession();
    if (session == nullptr || !session->IsOpen()) {
        Log::Error(LogEditorAudio,
                   "'{Path}' could not be created without an open editor asset session", args.path);
        return Result<AssetId>::Failure(ErrorCode::NotReady);
    }

    AssetOperationReport report(allocator);
    const Result<void> created =
        session->CreateAsset(args.path, args.type, init, report, args.choice);
    if (created) {
        return Result<AssetId>::Success(report.id);
    }

    Log::Error(LogEditorAudio, "'{Path}' could not be created ({Error}, {Diagnostic})", args.path,
               ErrorCodeName(created.Error()), AssetDiagnosticName(report.diagnostic.code));
    ui::NotificationInfo info(allocator);
    info.text = Text::Format(CreateFailedText, {{"Name", Text::FromValue(args.path)}});
    info.subText = Text::FromValue(ErrorCodeName(created.Error()));
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications.AddShowLogLink(info);
    (void)notifications.Add(Move(info));
    return Result<AssetId>::Failure(created.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
