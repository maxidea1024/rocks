#include "AssetBrowserDialogPrompter.h"

#include "../AssetBrowserLog.h"
#include "../Actions/AssetAdvancedCopyPlan.h"
#include "AssetAdvancedCopyReport.h"
#include "AssetBrowserClipboard.h"
#include "AssetImportOptionsView.h"

#include <AssetDatabase/AssetImportPreview.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <EditorFramework/Import/ImportReport.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// Asset Browser 물음 대화상자다(Docs/Design/RocksStrata 22.5절 ST8a5b 1·4·6).
namespace rocks::editor {

namespace {

// 참조자 목록 앞뒤 간격이다(단락 사이).
constexpr float ParagraphGap = 8.0f;

constexpr TextLiteral DeleteTitleText = Loc("AssetBrowser.Delete.Title", "Delete Assets");
constexpr TextLiteral DeleteMessageText =
    Loc("AssetBrowser.Delete.Message",
        "{Count, plural, one {Delete # asset?} other {Delete # assets?}}");
constexpr TextLiteral DeleteReferencedText =
    Loc("AssetBrowser.Delete.Referenced", "Other assets still reference them:");
constexpr TextLiteral DeleteMoreText = Loc("AssetBrowser.Delete.More", "and {Count} more");
constexpr TextLiteral DeleteEngineText =
    Loc("AssetBrowser.Delete.Engine",
        "Engine content can be used by other projects. Their references cannot be checked here.");
constexpr TextLiteral DeleteWarningText =
    Loc("AssetBrowser.Delete.Warning",
        "Aliases to these assets are removed, so references through old paths stay broken even "
        "after an undo. Unsaved edits cannot be restored.");
constexpr TextLiteral DeleteButtonText = ui::CommonText::Delete;
constexpr TextLiteral ForceDeleteButtonText = Loc("AssetBrowser.Delete.Force", "Force Delete");
constexpr TextLiteral CancelButtonText = ui::CommonText::Cancel;
constexpr TextLiteral DiscardTitleText = Loc("AssetBrowser.Discard.Title", "Unsaved Changes");
constexpr TextLiteral DiscardMessageText =
    Loc("AssetBrowser.Discard.Message",
        "{Count, plural, one {# open asset has unsaved edits.} other {# open assets have unsaved "
        "edits.}} Discard the edits and continue?");
// 폴더 삭제 확인 문구다(UE AssetViewUtils::DeleteFolders — 하나면 전체 경로, 여럿이면 수).
constexpr TextLiteral DeleteFolderTitleText = Loc("AssetBrowser.DeleteFolder.Title", "Delete");
constexpr TextLiteral DeleteFolderOneText =
    Loc("AssetBrowser.DeleteFolder.One", "Delete folder ''{Path}''?");
constexpr TextLiteral DeleteFolderManyText =
    Loc("AssetBrowser.DeleteFolder.Many",
        "{Count, plural, one {Delete # folder?} other {Delete # folders?}}");
constexpr TextLiteral FailureTitleText = Loc("AssetBrowser.Failure.Title", "Asset Browser");
constexpr TextLiteral LockedText =
    Loc("AssetBrowser.Failure.Locked",
        "Another process, such as a cook or a command, has locked the project. Try again when it "
        "finishes.");
constexpr TextLiteral ReferencedSinceText =
    Loc("AssetBrowser.Failure.ReferencedSince",
        "Other assets started referencing the copy, so it could not be undone.");
constexpr TextLiteral OccupiedText =
    Loc("AssetBrowser.Failure.Occupied",
        "Could not {Action} ''{Path}'': another asset or folder is already there.");
constexpr TextLiteral CrossMountReferenceText = Loc(
    "AssetBrowser.Failure.CrossMountReference",
    "Could not {Action} ''{Path}'': ''{Referencer}'' uses ''{Target}'', and an asset cannot use "
    "another one across these content folders after this change."
    "{More, plural, =0 {} one {\n\n# more reference is affected.} other {\n\n# more "
    "references are affected.}}");
constexpr TextLiteral StaleText =
    Loc("AssetBrowser.Failure.Stale",
        "''{Path}'' changed outside the Asset Browser, so this step cannot be undone. It was "
        "removed from the history.");
constexpr TextLiteral GeneralText =
    Loc("AssetBrowser.Failure.General", "Could not {Action} ''{Path}'' ({Error}).");
constexpr TextLiteral GeneralDiagnosticText =
    Loc("AssetBrowser.Failure.GeneralDiagnostic",
        "Could not {Action} ''{Path}'' ({Error}: {Diagnostic}).");
constexpr TextLiteral GeneralNoPathText =
    Loc("AssetBrowser.Failure.GeneralNoPath", "Could not {Action} ({Error}).");
constexpr TextLiteral RenameActionText = Loc("AssetBrowser.Action.Rename", "rename");
constexpr TextLiteral DuplicateActionText = Loc("AssetBrowser.Action.Duplicate", "duplicate");
constexpr TextLiteral DeleteActionText = Loc("AssetBrowser.Action.Delete", "delete");
constexpr TextLiteral UndoActionText = Loc("AssetBrowser.Action.Undo", "undo");
constexpr TextLiteral RedoActionText = Loc("AssetBrowser.Action.Redo", "redo");
constexpr TextLiteral MoveActionText = Loc("AssetBrowser.Action.Move", "move");
constexpr TextLiteral CopyActionText = Loc("AssetBrowser.Action.Copy", "copy");
constexpr TextLiteral ImportActionText = Loc("AssetBrowser.Action.Import", "import");
constexpr TextLiteral ReimportActionText = Loc("AssetBrowser.Action.Reimport", "reimport");
constexpr TextLiteral CreateFolderActionText =
    Loc("AssetBrowser.Action.CreateFolder", "create a folder at");
constexpr TextLiteral ConflictTitleText =
    Loc("AssetBrowser.ImportConflict.Title", "Asset Already Exists");
constexpr TextLiteral ConflictMessageText =
    Loc("AssetBrowser.ImportConflict.Message", "''{Name}'' already exists in ''{Folder}''.");
constexpr TextLiteral ConflictSourceText =
    Loc("AssetBrowser.ImportConflict.Source", "New file: {Source}");
constexpr TextLiteral ConflictOverwriteText =
    Loc("AssetBrowser.ImportConflict.OverwriteNote",
        "The existing asset is updated in place. This cannot be undone.");
constexpr TextLiteral ConflictReplaceText =
    Loc("AssetBrowser.ImportConflict.ReplaceNote",
        "The existing asset is moved to the trash. Undo restores it.");
constexpr TextLiteral OverwriteButtonText =
    Loc("AssetBrowser.ImportConflict.Overwrite", "Overwrite");
constexpr TextLiteral ReplaceButtonText = Loc("AssetBrowser.ImportConflict.Replace", "Replace");
constexpr TextLiteral KeepBothButtonText = Loc("AssetBrowser.ImportConflict.KeepBoth", "Keep Both");
constexpr TextLiteral SkipButtonText = Loc("AssetBrowser.ImportConflict.Skip", "Skip");
constexpr TextLiteral ApplyAllText =
    Loc("AssetBrowser.ImportConflict.ApplyAll", "Apply to all remaining");
constexpr TextLiteral FailuresImportTitleText =
    Loc("AssetBrowser.ImportFailures.ImportTitle", "Import");
constexpr TextLiteral FailuresReimportTitleText =
    Loc("AssetBrowser.ImportFailures.ReimportTitle", "Reimport");
constexpr TextLiteral ImportFailedText =
    Loc("AssetBrowser.ImportFailures.Import",
        "{Count, plural, one {# file could not be imported:} other {# files could not be "
        "imported:}}");
constexpr TextLiteral ReimportFailedText =
    Loc("AssetBrowser.ImportFailures.Reimport",
        "{Count, plural, one {# asset could not be reimported:} other {# assets could not be "
        "reimported:}}");
constexpr TextLiteral FailureLineText = Loc("AssetBrowser.ImportFailures.Line", "{File}: {Reason}");
constexpr TextLiteral NoImporterText =
    Loc("AssetBrowser.ImportFailures.NoImporter", "no importer accepts this file type");
constexpr TextLiteral InvalidNameReasonText =
    Loc("AssetBrowser.ImportFailures.InvalidName", "the file name cannot become an asset name");
constexpr TextLiteral UnsavedReasonText =
    Loc("AssetBrowser.ImportFailures.Unsaved", "the asset is open with unsaved edits");
constexpr TextLiteral LeftInTrashReasonText =
    Loc("AssetBrowser.ImportFailures.LeftInTrash",
        "the import failed and the replaced asset stays in the trash at {Trash}");
constexpr TextLiteral OkButtonText = ui::CommonText::Ok;
constexpr TextLiteral ImportOptionsImportText = Loc("AssetBrowser.ImportOptions.Import", "Import");
constexpr TextLiteral ImportOptionsCancelToolTipText =
    Loc("AssetBrowser.ImportOptions.CancelToolTip",
        "Cancels importing this file and the remaining files");
// 임포트 창의 Import 단추 번호다([Import][Cancel]).
constexpr usize ImportOptionsImportButton = 0;
// UE SAdvancedCopyReportDialog 제목·크기다(36장 36.3절 23).
constexpr TextLiteral AdvancedCopyTitleText =
    Loc("AssetBrowser.AdvancedCopy.Title", "Advanced Copy Asset Report");
constexpr Vec2 AdvancedCopyDialogSize{800.0f, 600.0f};
// 보고의 OK 단추 번호다([OK][Cancel]).
constexpr usize AdvancedCopyOkButton = 0;

Text ActionText(AssetBrowserActionKind action) noexcept {
    switch (action) {
    case AssetBrowserActionKind::Rename:
        return RenameActionText;
    case AssetBrowserActionKind::Duplicate:
        return DuplicateActionText;
    case AssetBrowserActionKind::Delete:
        return DeleteActionText;
    case AssetBrowserActionKind::Undo:
        return UndoActionText;
    case AssetBrowserActionKind::Redo:
        return RedoActionText;
    case AssetBrowserActionKind::Move:
        return MoveActionText;
    case AssetBrowserActionKind::Import:
    case AssetBrowserActionKind::ImportInto:
        return ImportActionText;
    case AssetBrowserActionKind::Reimport:
        return ReimportActionText;
    case AssetBrowserActionKind::CreateFolder:
        return CreateFolderActionText;
    case AssetBrowserActionKind::DeleteFolder:
        // 폴더 삭제 흐름의 실패는 안의 에셋이나 폴더 하나를 지우다 난다(경로가 그것이다).
        return DeleteActionText;
    case AssetBrowserActionKind::Copy:
    case AssetBrowserActionKind::AdvancedCopy:
        return CopyActionText;
    }

    return MoveActionText;
}

// 경로의 마지막 구성 요소다(OS 경로 '/'·'\', 논리 경로 '/').
StringView FailureFileName(StringView path) noexcept {
    usize at = path.ByteCount();
    while (at > 0 && path.Data()[at - 1] != '/' && path.Data()[at - 1] != '\\') {
        --at;
    }

    return path.SliceBytes(at, path.ByteCount() - at);
}

// 실패 줄의 사유 문구다(23장 STD56).
Text ImportReasonText(const AssetBrowserImportFailure& failure) noexcept {
    switch (failure.reason) {
    case AssetBrowserImportFailureReason::NoImporter:
        return NoImporterText;
    case AssetBrowserImportFailureReason::InvalidName:
        return InvalidNameReasonText;
    case AssetBrowserImportFailureReason::UnsavedEdits:
        return UnsavedReasonText;
    case AssetBrowserImportFailureReason::Locked:
        return ImportLockedReasonText();
    case AssetBrowserImportFailureReason::EditInProgress:
        return ImportEditOpenReasonText();
    case AssetBrowserImportFailureReason::LeftInTrash:
        return Text::Format(LeftInTrashReasonText,
                            {{"Trash", Text::FromValue(failure.detail.View())}});
    case AssetBrowserImportFailureReason::MissingImporter:
        return MissingImporterReasonText(failure.missingImporter);
    case AssetBrowserImportFailureReason::SourceNotPickable:
        return ImportSourceNotPickableReasonText(failure.detail.View());
    case AssetBrowserImportFailureReason::Failed:
        break;
    }

    return ImportFailureReasonText(failure.error, failure.diagnostic);
}

// 실패 갈래별 문구다(22.5절 ST8a5b 6).
Text FailureText(const AssetBrowserFailure& failure) noexcept {
    const Text error = Text::FromValue(ErrorCodeName(failure.error));
    switch (failure.kind) {
    case AssetBrowserFailureKind::Locked:
        return LockedText;
    case AssetBrowserFailureKind::ReferencedSince:
        return ReferencedSinceText;
    case AssetBrowserFailureKind::Occupied:
        return Text::Format(OccupiedText, {{"Action", ActionText(failure.action)},
                                           {"Path", Text::FromValue(failure.path)}});
    case AssetBrowserFailureKind::CrossMountReference: {
        // 분류가 이 갈래를 고를 때 conflicts는 비지 않는다(Classify).
        const AssetMoveConflict& first = failure.conflicts[0];
        return Text::Format(CrossMountReferenceText,
                            {{"Action", ActionText(failure.action)},
                             {"Path", Text::FromValue(failure.path)},
                             {"Referencer", Text::FromValue(first.referencerPath.View())},
                             {"Target", Text::FromValue(first.targetPath.View())},
                             {"More", static_cast<int64>(failure.conflicts.Size() - 1)}});
    }
    case AssetBrowserFailureKind::Stale:
        return Text::Format(StaleText, {{"Path", Text::FromValue(failure.path)}});
    case AssetBrowserFailureKind::General:
        break;
    }

    if (failure.path.IsEmpty()) {
        return Text::Format(GeneralNoPathText,
                            {{"Action", ActionText(failure.action)}, {"Error", error.Clone()}});
    }

    if (failure.diagnostic != AssetDiagnosticCode::None) {
        return Text::Format(
            GeneralDiagnosticText,
            {{"Action", ActionText(failure.action)},
             {"Path", Text::FromValue(failure.path)},
             {"Error", error.Clone()},
             {"Diagnostic", Text::FromValue(AssetDiagnosticName(failure.diagnostic))}});
    }

    return Text::Format(GeneralText, {{"Action", ActionText(failure.action)},
                                      {"Path", Text::FromValue(failure.path)},
                                      {"Error", error.Clone()}});
}

} // namespace

AssetBrowserDialogPrompter::AssetBrowserDialogPrompter(Allocator& allocator,
                                                       SharedPtr<ui::TextShaper> shaper,
                                                       const ui::Element& from) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), from_(from) {
}

AssetBrowserDialogPrompter::~AssetBrowserDialogPrompter() noexcept {
    // 표지를 먼저 놓아 닫힘 처리가 사라지는 이 객체를 부르지 않게 한다.
    token_.Reset();
    if (importOptions_) {
        importOptions_->Detach();
    }

    if (open_) {
        const SharedPtr<ui::CustomDialog> dialog = Move(open_);
        if (auto closed = dialog->Close(); !closed) {
            Log::Warning(LogAssetBrowser, "The Asset Browser dialog could not be closed ({Error})",
                         ErrorCodeName(closed.Error()));
        }
    }
}

ui::CustomDialog* AssetBrowserDialogPrompter::OpenDialog() const noexcept {
    return open_.Get();
}

bool AssetBrowserDialogPrompter::EnsureToken() noexcept {
    if (token_) {
        return true;
    }

    auto token = SharedPtr<LifetimeToken>::TryMake(allocator_);
    if (!token) {
        Log::Warning(LogAssetBrowser, "The Asset Browser dialog could not be prepared ({Error})",
                     ErrorCodeName(token.Error()));
        return false;
    }

    token_ = Move(token.Value());
    return true;
}

void AssetBrowserDialogPrompter::CloseOpen() noexcept {
    if (!open_) {
        return;
    }

    Log::Warning(LogAssetBrowser,
                 "The Asset Browser closed an open dialog to ask a new question; the open "
                 "question is answered with Cancel");
    const SharedPtr<ui::CustomDialog> dialog = open_;
    if (auto closed = dialog->Close(); !closed) {
        Log::Warning(LogAssetBrowser, "The Asset Browser dialog could not be closed ({Error})",
                     ErrorCodeName(closed.Error()));
        open_.Reset();
        // 닫히지 않은 창이 다음 물음의 options를 만지지 않게 한다.
        if (importOptions_) {
            importOptions_->Detach();
            importOptions_.Reset();
        }

        applyAll_.Reset();
    }
}

Result<SharedPtr<ui::Element>>
AssetBrowserDialogPrompter::MakeDeleteContent(const AssetBrowserDeletePrompt& prompt) noexcept {
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!column) {
        return Result<SharedPtr<ui::Element>>::Failure(column.Error());
    }

    const auto add = [&](const Text& text, float before) noexcept -> Result<void> {
        auto label = ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        return column.Value()->TryAddSlot(label.Value(), {.before = before});
    };

    auto added =
        add(Text::Format(DeleteMessageText, {{"Count", static_cast<int64>(prompt.count)}}), 0);
    if (added && prompt.IsReferenced()) {
        added = add(DeleteReferencedText, ParagraphGap);
        for (const String& path : prompt.referencers) {
            if (added) {
                added = add(Text::FromValue(path.View()), 0);
            }
        }

        if (added && prompt.hiddenReferencers != 0) {
            added = add(Text::Format(DeleteMoreText,
                                     {{"Count", static_cast<int64>(prompt.hiddenReferencers)}}),
                        0);
        }
    }

    if (added && prompt.engine) {
        added = add(DeleteEngineText, ParagraphGap);
    }

    if (added) {
        added = add(DeleteWarningText, ParagraphGap);
    }

    return added ? Result<SharedPtr<ui::Element>>::Success(column.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(added.Error());
}

void AssetBrowserDialogPrompter::ConfirmDelete(const AssetBrowserDeletePrompt& prompt,
                                               DeleteCallback&& onAnswer) noexcept {
    CloseOpen();
    // 참조자가 남거나 /Engine 에셋이 있으면 Force Delete만 있다(22.5절 ST8a5b 4).
    force_ = prompt.RequiresForce();
    auto content = MakeDeleteContent(prompt);
    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    Result<void> shown = !content         ? Result<void>::Failure(content.Error())
                         : !dialog        ? Result<void>::Failure(dialog.Error())
                         : !EnsureToken() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                          : Result<void>::Success();
    if (shown) {
        ui::CustomDialogButton buttons[] = {
            {.text = force_ ? Text(ForceDeleteButtonText) : Text(DeleteButtonText),
             .role = ui::CustomDialogButtonRole::Confirm,
             .primary = true},
            {.text = CancelButtonText, .role = ui::CustomDialogButtonRole::Cancel}};
        shown = dialog.Value()->Initialize(
            {.title = DeleteTitleText, .content = content.Value(), .buttons = buttons});
    }

    if (shown) {
        pendingDelete_ = Move(onAnswer);
        open_ = dialog.Value();
        shown = open_->Show(
            from_, ui::CustomDialog::ClosedCallback::CreateWeakLambda(
                       token_, [this](int32 result) noexcept { HandleDeleteClosed(result); }));
        if (!shown) {
            open_.Reset();
            onAnswer = Move(pendingDelete_);
        }
    }

    if (!shown) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not show the delete confirmation ({Error}); the "
                     "delete is canceled",
                     ErrorCodeName(shown.Error()));
        (void)onAnswer.ExecuteIfBound(AssetBrowserDeleteChoice::Cancel);
    }
}

void AssetBrowserDialogPrompter::HandleDeleteClosed(int32 result) noexcept {
    open_.Reset();
    DeleteCallback answer = Move(pendingDelete_);
    const AssetBrowserDeleteChoice choice = result != 0 ? AssetBrowserDeleteChoice::Cancel
                                            : force_    ? AssetBrowserDeleteChoice::ForceDelete
                                                        : AssetBrowserDeleteChoice::Delete;
    (void)answer.ExecuteIfBound(choice);
}

bool AssetBrowserDialogPrompter::ShowMessage(bool error, bool question, const Text& title,
                                             const Text& message) noexcept {
    CloseOpen();
    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(allocator_, allocator_, shaper_,
                                                        AssetBrowserClipboard());
    Result<void> shown = !dialog          ? Result<void>::Failure(dialog.Error())
                         : !EnsureToken() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                          : Result<void>::Success();
    if (shown) {
        shown = dialog.Value()->Initialize(
            {.category = error ? ui::AppMessageCategory::Error : ui::AppMessageCategory::Warning,
             .type = question ? ui::AppMessageType::YesNo : ui::AppMessageType::Ok,
             .message = message.Clone(),
             .title = title.Clone()});
    }

    if (shown) {
        open_ = dialog.Value();
        shown = dialog.Value()->Show(from_,
                                     ui::MessageDialog::ResultCallback::CreateWeakLambda(
                                         token_, [this](ui::AppReturnType result) noexcept {
                                             HandleMessageClosed(result == ui::AppReturnType::Yes);
                                         }));
        if (!shown) {
            open_.Reset();
        }
    }

    if (!shown) {
        Log::Warning(LogAssetBrowser, "The Asset Browser could not show a message ({Error})",
                     ErrorCodeName(shown.Error()));
    }

    return shown.IsOk();
}

void AssetBrowserDialogPrompter::ConfirmDiscard(usize dirtyCount,
                                                ConfirmCallback&& onAnswer) noexcept {
    // 앞 대화상자를 먼저 닫는다(닫힘 처리가 앞 물음에 아니오로 답한다 — 새 콜백을 먹지 않게).
    CloseOpen();
    pendingConfirm_ = Move(onAnswer);
    const Text message =
        Text::Format(DiscardMessageText, {{"Count", static_cast<int64>(dirtyCount)}});
    if (!ShowMessage(false, true, DiscardTitleText, message)) {
        // 묻지 못한 편집은 버리지 않는다.
        ConfirmCallback answer = Move(pendingConfirm_);
        (void)answer.ExecuteIfBound(false);
    }
}

void AssetBrowserDialogPrompter::ConfirmDeleteFolders(const AssetBrowserFolderDeletePrompt& prompt,
                                                      ConfirmCallback&& onAnswer) noexcept {
    // 앞 대화상자를 먼저 닫는다(ConfirmDiscard와 같다).
    CloseOpen();
    pendingConfirm_ = Move(onAnswer);
    const Text message =
        prompt.count == 1
            ? Text::Format(DeleteFolderOneText, {{"Path", Text::FromValue(prompt.path)}})
            : Text::Format(DeleteFolderManyText, {{"Count", static_cast<int64>(prompt.count)}});
    if (!ShowMessage(false, true, DeleteFolderTitleText, message)) {
        // 묻지 못한 삭제는 하지 않는다.
        ConfirmCallback answer = Move(pendingConfirm_);
        (void)answer.ExecuteIfBound(false);
    }
}

void AssetBrowserDialogPrompter::ShowFailure(const AssetBrowserFailure& failure) noexcept {
    // 실패 알림은 답이 없다(로그 Warning은 동작이 남겼다).
    (void)ShowMessage(true, false, FailureTitleText, FailureText(failure));
}

Result<void>
AssetBrowserDialogPrompter::ShowCustom(ui::CustomDialog::Args&& args,
                                       ui::CustomDialog::ClosedCallback&& onClosed) noexcept {
    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    if (auto initialized = dialog.Value()->Initialize(rocks::Move(args)); !initialized) {
        return initialized;
    }

    open_ = dialog.Value();
    auto shown = open_->Show(from_, rocks::Move(onClosed));
    if (!shown) {
        open_.Reset();
    }

    return shown;
}

Result<void> AssetBrowserDialogPrompter::MakeApplyToAll(const Text& text, bool checked) noexcept {
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    if (!check) {
        return Result<void>::Failure(check.Error());
    }

    auto label = ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    auto made = check.Value()->AddLabel(label.Value());
    if (made && checked) {
        made = check.Value()->SetState(ui::CheckState::Checked);
    }

    if (made) {
        applyAll_ = check.Value();
    }

    return made;
}

bool AssetBrowserDialogPrompter::TakeApplyToAll() noexcept {
    const SharedPtr<ui::CheckBox> check = Move(applyAll_);
    return check && check->GetState() == ui::CheckState::Checked;
}

Result<SharedPtr<ui::Element>> AssetBrowserDialogPrompter::MakeImportConflictContent(
    const AssetBrowserImportConflict& conflict) noexcept {
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!column) {
        return Result<SharedPtr<ui::Element>>::Failure(column.Error());
    }

    const auto add = [&](const Text& text, float before) noexcept -> Result<void> {
        auto label = ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        return column.Value()->TryAddSlot(label.Value(), {.before = before});
    };

    // 이름·폴더는 대상 논리 경로에서 푼다(풀 수 없으면 경로 그대로).
    auto parsed = ParseLogicalPath(allocator_, conflict.path);
    const StringView name = parsed ? parsed.Value().Name() : conflict.path;
    const StringView folder = parsed ? parsed.Value().Directory() : StringView();
    auto added = add(Text::Format(ConflictMessageText, {{"Name", Text::FromValue(name)},
                                                        {"Folder", Text::FromValue(folder)}}),
                     0);
    if (added) {
        added =
            add(Text::Format(ConflictSourceText, {{"Source", Text::FromValue(conflict.source)}}),
                ParagraphGap);
    }

    if (added) {
        added = add(conflict.overwrite ? Text(ConflictOverwriteText) : Text(ConflictReplaceText),
                    ParagraphGap);
    }

    return added ? Result<SharedPtr<ui::Element>>::Success(column.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(added.Error());
}

void AssetBrowserDialogPrompter::ResolveImportConflict(const AssetBrowserImportConflict& conflict,
                                                       ImportConflictCallback&& onAnswer) noexcept {
    CloseOpen();
    overwrite_ = conflict.overwrite;
    applyAll_.Reset();
    auto content = MakeImportConflictContent(conflict);
    Result<void> shown = !content         ? Result<void>::Failure(content.Error())
                         : !EnsureToken() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                          : Result<void>::Success();
    // 남은 파일이 있을 때만 "Apply to all remaining"이 있다(23장 STD53).
    if (shown && conflict.more) {
        shown = MakeApplyToAll(ApplyAllText, false);
    }

    if (shown) {
        ui::CustomDialogButton buttons[] = {
            {.text = overwrite_ ? Text(OverwriteButtonText) : Text(ReplaceButtonText),
             .role = ui::CustomDialogButtonRole::Confirm,
             .primary = true},
            {.text = KeepBothButtonText},
            {.text = SkipButtonText},
            {.text = CancelButtonText, .role = ui::CustomDialogButtonRole::Cancel}};
        pendingImport_ = Move(onAnswer);
        shown =
            ShowCustom({.title = ConflictTitleText,
                        .content = content.Value(),
                        .buttons = buttons,
                        .beforeButtons = applyAll_},
                       ui::CustomDialog::ClosedCallback::CreateWeakLambda(
                           token_, [this](int32 result) noexcept { HandleImportClosed(result); }));
        if (!shown) {
            onAnswer = Move(pendingImport_);
        }
    }

    if (!shown) {
        applyAll_.Reset();
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not ask about an existing asset ({Error}); the "
                     "import is canceled",
                     ErrorCodeName(shown.Error()));
        (void)onAnswer.ExecuteIfBound(AssetBrowserImportAnswer{});
    }
}

void AssetBrowserDialogPrompter::HandleImportClosed(int32 result) noexcept {
    open_.Reset();
    ImportConflictCallback answer = Move(pendingImport_);
    // 단추 순서: [Overwrite|Replace][Keep Both][Skip][Cancel] — 그 밖(창 닫기)은 Cancel이다.
    AssetBrowserImportAnswer chosen;
    switch (result) {
    case 0:
        chosen.choice =
            overwrite_ ? AssetBrowserImportChoice::Overwrite : AssetBrowserImportChoice::Replace;
        break;
    case 1:
        chosen.choice = AssetBrowserImportChoice::KeepBoth;
        break;
    case 2:
        chosen.choice = AssetBrowserImportChoice::Skip;
        break;
    default:
        chosen.choice = AssetBrowserImportChoice::Cancel;
        break;
    }

    chosen.applyToAll = TakeApplyToAll();
    (void)answer.ExecuteIfBound(chosen);
}

Result<SharedPtr<ui::Element>> AssetBrowserDialogPrompter::MakeImportFailureContent(
    const AssetBrowserImportFailureList& list) noexcept {
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!column) {
        return Result<SharedPtr<ui::Element>>::Failure(column.Error());
    }

    const auto add = [&](const Text& text, float before) noexcept -> Result<void> {
        auto label = ui::MakePlainLabel(allocator_, shaper_, text, ui::NormalFontSize);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        return column.Value()->TryAddSlot(label.Value(), {.before = before});
    };

    const int64 count = static_cast<int64>(list.failures.Size() + list.hidden);
    const bool reimport = list.action == AssetBrowserActionKind::Reimport;
    auto added =
        add(Text::Format(reimport ? ReimportFailedText : ImportFailedText, {{"Count", count}}), 0);
    for (const AssetBrowserImportFailure& failure : list.failures) {
        if (added) {
            added =
                add(Text::Format(FailureLineText,
                                 {{"File", Text::FromValue(FailureFileName(failure.source.View()))},
                                  {"Reason", ImportReasonText(failure)}}),
                    0);
        }
    }

    if (added && list.hidden != 0) {
        added = add(Text::Format(DeleteMoreText, {{"Count", static_cast<int64>(list.hidden)}}), 0);
    }

    return added ? Result<SharedPtr<ui::Element>>::Success(column.Value())
                 : Result<SharedPtr<ui::Element>>::Failure(added.Error());
}

void AssetBrowserDialogPrompter::ShowImportFailures(
    const AssetBrowserImportFailureList& list) noexcept {
    // 실패 알림은 답이 없다(줄마다 로그 Warning은 동작이 남겼다).
    CloseOpen();
    auto content = MakeImportFailureContent(list);
    Result<void> shown = !content         ? Result<void>::Failure(content.Error())
                         : !EnsureToken() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                          : Result<void>::Success();
    if (shown) {
        ui::CustomDialogButton buttons[] = {
            {.text = OkButtonText, .role = ui::CustomDialogButtonRole::Confirm, .primary = true}};
        shown = ShowCustom({.title = list.action == AssetBrowserActionKind::Reimport
                                         ? Text(FailuresReimportTitleText)
                                         : Text(FailuresImportTitleText),
                            .content = content.Value(),
                            .buttons = buttons,
                            .icon = ui::icons::Warning,
                            .iconColor = ui::ThemeSlot::Error},
                           ui::CustomDialog::ClosedCallback::CreateWeakLambda(
                               token_, [this](int32) noexcept { open_.Reset(); }));
    }

    if (!shown) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not show the import failures ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void AssetBrowserDialogPrompter::HandleMessageClosed(bool yes) noexcept {
    open_.Reset();
    ConfirmCallback answer = Move(pendingConfirm_);
    (void)answer.ExecuteIfBound(yes);
}

void AssetBrowserDialogPrompter::ChooseImportOptions(
    const AssetBrowserImportOptionsQuestion& question, ImportOptionsCallback&& onAnswer) noexcept {
    CloseOpen();
    importOptions_.Reset();
    applyAll_.Reset();
    auto view = SharedPtr<AssetImportOptionsView>::TryMake(allocator_, allocator_, shaper_);
    Result<void> shown = !view            ? Result<void>::Failure(view.Error())
                         : !EnsureToken() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                          : Result<void>::Success();
    if (shown) {
        shown = view.Value()->Initialize(question);
    }

    if (shown && question.canApplyToAll) {
        shown = MakeApplyToAll(question.options->applyToAllLabel, question.applyToAll);
    }

    if (shown) {
        ui::CustomDialogButton buttons[] = {{.text = ImportOptionsImportText,
                                             .role = ui::CustomDialogButtonRole::Confirm,
                                             .primary = true,
                                             .enabled = view.Value()->CanImport()},
                                            {.text = CancelButtonText,
                                             .toolTip = ImportOptionsCancelToolTipText,
                                             .role = ui::CustomDialogButtonRole::Cancel}};
        pendingImportOptions_ = Move(onAnswer);
        importOptions_ = view.Value();
        shown = ShowCustom(
            {.title = question.options->title.Clone(),
             .content = view.Value(),
             .buttons = buttons,
             .beforeButtons = applyAll_,
             .scrollBoxMaxHeight = ImportOptionsMaxHeight},
            ui::CustomDialog::ClosedCallback::CreateWeakLambda(
                token_, [this](int32 result) noexcept { HandleImportOptionsClosed(result); }));
        if (!shown) {
            onAnswer = Move(pendingImportOptions_);
            importOptions_.Reset();
        }
    }

    if (!shown) {
        applyAll_.Reset();
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not show the import options ({Error}); the import "
                     "is canceled",
                     ErrorCodeName(shown.Error()));
        (void)onAnswer.ExecuteIfBound(AssetBrowserImportOptionsAnswer{});
        return;
    }

    // 고른 데이터가 없으면 Import를 끈다(UE CanImport).
    view.Value()->SetOnChanged(
        Delegate<void(bool)>::CreateWeakLambda(token_, [this](bool canImport) noexcept {
            if (!open_) {
                return;
            }

            if (auto enabled = open_->SetButtonEnabled(ImportOptionsImportButton, canImport);
                !enabled) {
                Log::Warning(LogAssetBrowser, "The Import button could not be updated ({Error})",
                             ErrorCodeName(enabled.Error()));
            }
        }));
}

void AssetBrowserDialogPrompter::HandleImportOptionsClosed(int32 result) noexcept {
    open_.Reset();
    ImportOptionsCallback answer = Move(pendingImportOptions_);
    const SharedPtr<AssetImportOptionsView> view = Move(importOptions_);
    const bool applyToAll = TakeApplyToAll();
    if (!view) {
        (void)answer.ExecuteIfBound(AssetBrowserImportOptionsAnswer{});
        return;
    }

    // 답한 뒤 동작이 options를 놓는다. 닫은 창은 다음 프레임에 빠지므로 내용이 먼저 놓는다.
    view->Detach();
    (void)answer.ExecuteIfBound(
        AssetBrowserImportOptionsAnswer{.proceed = result == int32{ImportOptionsImportButton},
                                        .sequence = view->IsSequence(),
                                        .applyToAll = applyToAll});
}

ui::CheckBox* AssetBrowserDialogPrompter::ApplyToAllCheck() const noexcept {
    return open_ ? applyAll_.Get() : nullptr;
}

AssetImportOptionsView* AssetBrowserDialogPrompter::OpenImportOptions() const noexcept {
    return open_ ? importOptions_.Get() : nullptr;
}

void AssetBrowserDialogPrompter::ReviewAdvancedCopy(const AssetBrowserAdvancedCopyReview& review,
                                                    AdvancedCopyCallback&& onAnswer) noexcept {
    CloseOpen();
    advancedCopy_.Reset();
    auto report = SharedPtr<AssetAdvancedCopyReport>::TryMake(allocator_, allocator_, shaper_);
    Result<void> shown = !report          ? Result<void>::Failure(report.Error())
                         : !EnsureToken() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                          : Result<void>::Success();
    if (shown) {
        shown = report.Value()->Initialize(review);
    }

    if (shown) {
        ui::CustomDialogButton buttons[] = {
            {.text = OkButtonText,
             .role = ui::CustomDialogButtonRole::Confirm,
             .primary = true,
             .enabled = review.plan->HasChecked()},
            {.text = CancelButtonText, .role = ui::CustomDialogButtonRole::Cancel}};
        pendingAdvancedCopy_ = Move(onAnswer);
        advancedCopy_ = report.Value();
        shown = ShowCustom(
            {.title = AdvancedCopyTitleText,
             .content = report.Value(),
             .buttons = buttons,
             .useScrollBox = false,
             .clientSize = AdvancedCopyDialogSize},
            ui::CustomDialog::ClosedCallback::CreateWeakLambda(
                token_, [this](int32 result) noexcept { HandleAdvancedCopyClosed(result); }));
        if (!shown) {
            onAnswer = Move(pendingAdvancedCopy_);
            advancedCopy_.Reset();
        }
    }

    if (!shown) {
        Log::Warning(LogAssetBrowser,
                     "The Asset Browser could not show the Advanced Copy report ({Error}); the "
                     "copy is canceled",
                     ErrorCodeName(shown.Error()));
        (void)onAnswer.ExecuteIfBound(false, StringView(), StringView());
        return;
    }

    // 켠 행이 없으면 OK를 끈다(36.6절 39).
    report.Value()->SetOnCheckedChanged(
        Delegate<void(bool)>::CreateWeakLambda(token_, [this](bool hasChecked) noexcept {
            if (!open_) {
                return;
            }

            if (auto enabled = open_->SetButtonEnabled(AdvancedCopyOkButton, hasChecked);
                !enabled) {
                Log::Warning(LogAssetBrowser,
                             "The Advanced Copy OK button could not be updated ({Error})",
                             ErrorCodeName(enabled.Error()));
            }
        }));
}

void AssetBrowserDialogPrompter::HandleAdvancedCopyClosed(int32 result) noexcept {
    open_.Reset();
    AdvancedCopyCallback answer = Move(pendingAdvancedCopy_);
    const SharedPtr<AssetAdvancedCopyReport> report = Move(advancedCopy_);
    // 단추 순서: [OK][Cancel] — 그 밖(창 닫기)은 Cancel이다. 글은 답하는 동안 내용이 쥔다(창이
    // 내용을 쥔 채 다음 프레임에 빠진다 — report도 쥔다).
    const bool ok = result == static_cast<int32>(AdvancedCopyOkButton) && report;
    (void)answer.ExecuteIfBound(ok, ok ? report->FindText() : StringView(),
                                ok ? report->ReplaceText() : StringView());
}

AssetAdvancedCopyReport* AssetBrowserDialogPrompter::OpenAdvancedCopyReport() const noexcept {
    return open_ ? advancedCopy_.Get() : nullptr;
}

} // namespace rocks::editor
