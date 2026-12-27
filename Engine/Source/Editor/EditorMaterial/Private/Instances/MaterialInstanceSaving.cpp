#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialInstanceSaving.h"

#include "../EditorMaterialLog.h"
#include "MaterialInstanceCreation.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Base/InitializerList.h>
#include <Core/Delegate.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorFramework/Shell/AssetEditorWindow.h>
#include <EditorFramework/Shell/PathPickerMode.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral InstanceSaveTitleText =
    Loc("MaterialEditor.Instance.SaveTitle", "Save Asset As");
constexpr TextLiteral InstanceSaveFailedText =
    Loc("MaterialEditor.Instance.SaveFailed", "The material instance was not saved");
constexpr TextLiteral FunctionInstanceSaveFailedText = Loc(
    "MaterialEditor.FunctionInstance.SaveFailed", "The material function instance was not saved");
constexpr TextLiteral InstancePathTakenText =
    Loc("MaterialEditor.Instance.PathTaken", "An asset already exists at {Path}.");
constexpr TextLiteral InstanceSavedText = Loc("MaterialEditor.Instance.Saved", "Saved {Name}");
constexpr TextLiteral InstanceShowSavedText =
    Loc("MaterialEditor.Instance.ShowSaved", "Show in Asset Browser");

void NotifyInstanceSaved(Allocator& allocator, const MaterialInstanceSaving& saving,
                         AssetId asset) noexcept {
    String path(allocator);
    auto name = Result<LogicalPath>::Failure(ErrorCode::NotFound);
    if (const auto entry = saving.assets->Service().Index().FindById(asset);
        entry && path.TryAssign(entry.Value()->path.View())) {
        name = ParseLogicalPath(allocator, path.View());
    }

    ui::NotificationInfo notice(allocator);
    notice.text =
        Text::Format(Text(InstanceSavedText),
                     {{"Name", Text::FromValue(name ? name.Value().Name() : path.View())}});
    notice.defaultState = ui::NotificationCompletionState::Success;
    notice.hyperlinkText = Text(InstanceShowSavedText);
    // 알림은 창이 닫힌 뒤에도 남는다. 셸 서비스는 알림보다 오래 산다.
    notice.onHyperlink =
        Delegate<void()>::CreateLambda([browsing = saving.browsing, asset]() noexcept {
            if (browsing != nullptr) {
                (void)browsing->ShowAsset(asset);
            }
        });
    saving.window->Notify(Move(notice), false);
}

} // namespace

Text MaterialInstanceSaveFailedText(bool isFunction) noexcept {
    return Text(isFunction ? FunctionInstanceSaveFailedText : InstanceSaveFailedText);
}

Result<void> AskMaterialInstancePath(Allocator& allocator, const MaterialInstanceSaving& saving,
                                     const ui::Element& owner, AssetId base, const Text& failed,
                                     PathDialogCallback&& onChosen) noexcept {
    if (saving.assets == nullptr || saving.browsing == nullptr ||
        saving.browsing->IsPathDialogOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    String folder(allocator);
    String name(allocator);
    Result<void> asked = SuggestMaterialInstancePath(*saving.assets, base, folder, name);
    if (asked) {
        asked = saving.browsing->OpenPathDialog(owner,
                                                {.title = Text(InstanceSaveTitleText),
                                                 .mode = PathPickerMode::AssetName,
                                                 .defaultFolder = folder.View(),
                                                 .defaultName = name.View()},
                                                Move(onChosen));
    }

    if (!asked) {
        Log::Error(LogEditorMaterial,
                   "The path of the new material instance could not be asked for ({Error})",
                   ErrorCodeName(asked.Error()));
        if (saving.window != nullptr) {
            saving.window->ShowError(failed, Text::FromValue(ErrorCodeName(asked.Error())));
        }
    }

    return asked;
}

Result<void> CheckNewMaterialInstancePath(EditorAssetSession& session, StringView path,
                                          AssetOperationReport& report) noexcept {
    const Result<bool> isFree = session.IsPathAvailable(path, report);
    if (!isFree) {
        return Result<void>::Failure(isFree.Error());
    }

    return isFree.Value() ? Result<void>::Success()
                          : Result<void>::Failure(ErrorCode::AlreadyExists);
}

Result<AssetId> SaveNewMaterialInstance(Allocator& allocator, EditorAssetSession& session,
                                        const NewMaterialInstanceArgs& args) noexcept {
    AssetOperationReport report(allocator);
    const Result<void> checked = CheckNewMaterialInstancePath(session, args.path, report);
    Result<AssetId> made = checked ? CreateMaterialInstance(session, args, report)
                                   : Result<AssetId>::Failure(checked.Error());
    if (!made) {
        Log::Error(LogEditorMaterial,
                   "The material instance '{Path}' could not be created ({Error}, {Diagnostic})",
                   args.path, ErrorCodeName(made.Error()),
                   AssetDiagnosticName(report.diagnostic.code));
    }

    return made;
}

void ShowMaterialInstanceSaved(Allocator& allocator, const MaterialInstanceSaving& saving,
                               const Result<AssetId>& made, StringView path,
                               const Text& failed) noexcept {
    if (saving.window == nullptr || saving.assets == nullptr) {
        return;
    }

    if (made) {
        NotifyInstanceSaved(allocator, saving, made.Value());
        return;
    }

    saving.window->ShowError(
        failed, made.Error() == ErrorCode::AlreadyExists
                    ? Text::Format(Text(InstancePathTakenText), {{"Path", Text::FromValue(path)}})
                    : Text::FromValue(ErrorCodeName(made.Error())));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
