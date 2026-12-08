#include "AssetBrowserDialogPrompter.h"

#include "../AssetBrowserLog.h"
#include "AssetBrowserClipboard.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/VerticalStack.h>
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
constexpr TextLiteral DeleteButtonText = Loc("AssetBrowser.Delete.Delete", "Delete");
constexpr TextLiteral ForceDeleteButtonText = Loc("AssetBrowser.Delete.Force", "Force Delete");
constexpr TextLiteral CancelButtonText = Loc("AssetBrowser.Delete.Cancel", "Cancel");
constexpr TextLiteral DiscardTitleText = Loc("AssetBrowser.Discard.Title", "Unsaved Changes");
constexpr TextLiteral DiscardMessageText =
    Loc("AssetBrowser.Discard.Message",
        "{Count, plural, one {# open asset has unsaved edits.} other {# open assets have unsaved "
        "edits.}} Discard the edits and continue?");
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
    }

    return MoveActionText;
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

void AssetBrowserDialogPrompter::ShowFailure(const AssetBrowserFailure& failure) noexcept {
    // 실패 알림은 답이 없다(로그 Warning은 동작이 남겼다).
    (void)ShowMessage(true, false, FailureTitleText, FailureText(failure));
}

void AssetBrowserDialogPrompter::HandleMessageClosed(bool yes) noexcept {
    open_.Reset();
    ConfirmCallback answer = Move(pendingConfirm_);
    (void)answer.ExecuteIfBound(yes);
}

} // namespace rocks::editor
