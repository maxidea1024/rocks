#include "ShellSaveContent.h"

#include "ShellAssetEditing.h"
#include "ShellMissingReferences.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/CommonText.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// Save Content 물음 글자다(Docs/Design/RocksStrata 33.10절 10 — UE PackagesDialogModule 문구).
constexpr TextLiteral SaveContentTitleText = Loc("Shell.SaveContent.Title", "Save Content");
constexpr TextLiteral SaveContentMessageText =
    Loc("Shell.SaveContent.Message", "Select Content to Save");
constexpr TextLiteral SaveContentSaveText = Loc("Shell.SaveContent.SaveSelected", "Save Selected");
constexpr TextLiteral SaveContentSaveToolTip =
    Loc("Shell.SaveContent.SaveSelectedToolTip", "Attempt to save the selected content");
constexpr TextLiteral SaveContentDontSaveText = Loc("Shell.SaveContent.DontSave", "Don''t Save");
constexpr TextLiteral SaveContentDontSaveToolTip =
    Loc("Shell.SaveContent.DontSaveToolTip", "Do not save any content");
constexpr TextLiteral SaveContentCancelToolTip = Loc(
    "Shell.SaveContent.CancelToolTip", "Do not save any content and cancel the current operation");
constexpr TextLiteral SaveContentFailedTitleText =
    Loc("Shell.SaveContent.FailedTitle", "Packages Failed To Save");
constexpr TextLiteral SaveContentFailedText =
    Loc("Shell.SaveContent.Failed", "{Name} could not be saved ({Error}, {Diagnostic}).");
constexpr TextLiteral SaveContentFirstFailedText =
    Loc("Shell.SaveContent.FirstFailed",
        "{Name} could not be saved. {Other} must be saved first, but it could not be saved "
        "({Error}, {Diagnostic}).");

// 행 모양이다(이름 열 최소 폭·열 사이·행 사이·글과 목록 사이 — Autosave Restore 창과 같은 값).
constexpr float SaveContentNameColumnWidth = 220.0f;
constexpr float SaveContentColumnGap = 16.0f;
constexpr float SaveContentRowGap = 2.0f;
constexpr float SaveContentListGap = 12.0f;

bool ContainsAsset(Span<const AssetId> ids, AssetId id) noexcept {
    for (const AssetId each : ids) {
        if (each == id) {
            return true;
        }
    }

    return false;
}

// 경로 글은 흐린 글자다.
void MakeSaveContentSubdued(ui::TextLabel& label) noexcept {
    label.SetColor(ui::ColorRef{.source = ui::ColorSource::SubduedForeground,
                                .slot = ui::ThemeSlot::White,
                                .value = LinearColor{1, 1, 1, 1}});
}

} // namespace

ShellSaveContent::ShellSaveContent(Allocator& allocator, ShellAssetEditing& editing,
                                   SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), editing_(editing), shaper_(Move(shaper)), rows_(allocator),
      checks_(allocator) {
}

ShellSaveContent::~ShellSaveContent() noexcept {
    DetachWindow();
}

void ShellSaveContent::AttachWindow(const SharedPtr<ui::Element>& anchor) noexcept {
    anchor_ = anchor;
}

void ShellSaveContent::DetachWindow() noexcept {
    if (prompt_ && prompt_->IsOpen()) {
        (void)prompt_->Close();
    }

    if (failureDialog_ && failureDialog_->IsOpen()) {
        (void)failureDialog_->Close();
    }

    prompt_.Reset();
    failureDialog_.Reset();
    pending_ = {};
    pendingMissing_ = {};
    anchor_.Reset();
}

bool ShellSaveContent::HasDirty() const noexcept {
    Array<AssetId> dirty(allocator_);
    if (auto collected = editing_.DirtyPackages(dirty); !collected) {
        Log::Warning(LogEditorFramework,
                     "The dirty asset packages could not be listed ({Error}); the exit asks anyway",
                     ErrorCodeName(collected.Error()));
        return true;
    }

    return !dirty.IsEmpty();
}

Result<void> ShellSaveContent::CollectRows(Array<SaveContentRow>& out) const noexcept {
    Array<AssetId> dirty(allocator_);
    if (auto collected = editing_.DirtyPackages(dirty); !collected) {
        return collected;
    }

    EditorAssetSession& assets = editing_.Assets();
    for (const AssetId id : dirty) {
        const StringView text = editing_.PathOf(id);
        auto path = ParseLogicalPath(allocator_, text);
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        SaveContentRow row{.id = id,
                           .name = String(allocator_),
                           .path = String(allocator_),
                           .first = Array<AssetId>(allocator_)};
        auto built = row.name.TryAssign(path.Value().Name());
        if (built) {
            built = row.path.TryAssign(text);
        }

        if (built) {
            built = assets.Packages().PendingSaves(id, row.first);
        }

        if (built) {
            built = out.TryPushBack(Move(row));
        }

        if (!built) {
            return built;
        }
    }

    return Result<void>::Success();
}

Result<void> ShellSaveContent::SaveSelected(Span<const AssetId> ids, SaveContentFailure* failure,
                                            Array<AssetId>* refused,
                                            Span<const EditorApprovedDrop> approvedDrops) noexcept {
    Array<AssetId> done(allocator_);
    Array<AssetId> also(allocator_);
    Array<AssetId> outside(allocator_);
    for (const AssetId id : ids) {
        if (ContainsAsset(done.View(), id)) {
            continue;
        }

        AssetDiagnostic diagnostic;
        auto saved = editing_.Save(id, &diagnostic, &also, approvedDrops);
        // done에 적지 못하면(할당 실패) 한 번 더 저장할 뿐이다. 알림에 적지 못한 것은 로그로
        // 남긴다.
        (void)done.TryAppend(also.View());
        outside.Clear();
        for (const AssetId each : also) {
            if (!ContainsAsset(ids, each) && !outside.TryPushBack(each)) {
                Log::Info(LogEditorFramework, "Asset {Id} was also saved", each);
            }
        }

        editing_.ReportAlsoSaved(id, outside.View(), static_cast<bool>(saved));
        if (!saved) {
            if (failure != nullptr) {
                *failure =
                    SaveContentFailure{.id = id, .error = saved.Error(), .diagnostic = diagnostic};
            }

            if (refused != nullptr && missing_ != nullptr && missing_->IsRefusal(diagnostic) &&
                refused->TryPushBack(id)) {
                continue;
            }

            return saved;
        }
    }

    return Result<void>::Success();
}

void ShellSaveContent::Confirm(Continuation&& next) noexcept {
    if (IsPrompting()) {
        Log::Info(LogEditorFramework,
                  "A Save Content prompt is already open; the request is ignored");
        return;
    }

    rows_.Clear();
    checks_.Clear();
    if (auto collected = CollectRows(rows_); !collected) {
        // 묻지 못한 변경은 버리지 않는다.
        Log::Error(
            LogEditorFramework,
            "The dirty asset packages could not be listed ({Error}); the request is canceled",
            ErrorCodeName(collected.Error()));
        rows_.Clear();
        return;
    }

    if (rows_.IsEmpty()) {
        next.ExecuteIfBound();
        return;
    }

    if (!anchor_) {
        Log::Error(LogEditorFramework,
                   "The Save Content prompt has no window; the request is canceled");
        return;
    }

    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    Result<void> shown = dialog ? Result<void>::Success() : Result<void>::Failure(dialog.Error());
    SharedPtr<ui::Element> content;
    if (shown) {
        auto built = BuildContent();
        if (built) {
            content = Move(built.Value());
        } else {
            shown = Result<void>::Failure(built.Error());
        }
    }

    if (shown) {
        // 순서는 SaveContentButton이다.
        ui::CustomDialogButton buttons[] = {
            {.text = SaveContentSaveText,
             .toolTip = SaveContentSaveToolTip,
             .role = ui::CustomDialogButtonRole::Confirm,
             .primary = true},
            {.text = SaveContentDontSaveText, .toolTip = SaveContentDontSaveToolTip},
            {.text = ui::CommonText::Cancel,
             .toolTip = SaveContentCancelToolTip,
             .role = ui::CustomDialogButtonRole::Cancel}};
        shown = dialog.Value()->Initialize(
            {.title = SaveContentTitleText, .content = content, .buttons = buttons});
    }

    if (shown) {
        pending_ = Move(next);
        prompt_ = dialog.Value();
        ShellSaveContent* self = this;
        shown = prompt_->Show(*anchor_,
                              ui::CustomDialog::ClosedCallback::CreateLambda(
                                  [self](int32 result) noexcept { self->HandleClosed(result); }));
        if (!shown) {
            pending_ = {};
            prompt_.Reset();
        }
    }

    if (!shown) {
        Log::Warning(LogEditorFramework, "The Save Content prompt could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
        rows_.Clear();
        checks_.Clear();
    }
}

bool ShellSaveContent::IsPrompting() const noexcept {
    return IsContentOpen() || (missing_ != nullptr && missing_->IsPrompting());
}

bool ShellSaveContent::IsContentOpen() const noexcept {
    return prompt_ && prompt_->IsOpen();
}

ui::CustomDialog* ShellSaveContent::Dialog() const noexcept {
    return IsContentOpen() ? prompt_.Get() : nullptr;
}

ui::CheckBox* ShellSaveContent::RowCheck(usize index) const noexcept {
    return index < checks_.Size() ? checks_[index].Get() : nullptr;
}

Result<SharedPtr<ui::Element>> ShellSaveContent::BuildContent() noexcept {
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!column) {
        return Result<SharedPtr<ui::Element>>::Failure(column.Error());
    }

    auto message =
        ui::MakePlainLabel(allocator_, shaper_, SaveContentMessageText, ui::NormalFontSize);
    Result<void> built = message ? column.Value()->TryAddSlot(message.Value(), ui::Auto)
                                 : Result<void>::Failure(message.Error());
    for (usize index = 0; built && index < rows_.Size(); ++index) {
        built = AddRow(*column.Value(), rows_[index]);
    }

    if (!built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(Move(column.Value()));
}

Result<void> ShellSaveContent::AddRow(ui::VerticalStack& column,
                                      const SaveContentRow& row) noexcept {
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    if (!line || !check) {
        return Result<void>::Failure(!line ? line.Error() : check.Error());
    }

    auto name = ui::MakePlainLabel(allocator_, shaper_, Text::FromValue(row.name.View()),
                                   ui::NormalFontSize);
    auto path = ui::MakePlainLabel(allocator_, shaper_, Text::FromValue(row.path.View()),
                                   ui::NormalFontSize);
    if (!name || !path) {
        return Result<void>::Failure(!name ? name.Error() : path.Error());
    }

    // 이름 글이 고르기 칸의 레이블이다(글을 눌러도 고른다 — 처음 켜짐, UE와 같다).
    MakeSaveContentSubdued(*path.Value());
    Result<void> built = check.Value()->AddLabel(name.Value());
    if (built) {
        built = check.Value()->SetState(ui::CheckState::Checked);
        ShellSaveContent* self = this;
        const usize index = checks_.Size();
        check.Value()->SetOnChanged(Delegate<void(ui::CheckState)>::CreateLambda(
            [self, index](ui::CheckState state) noexcept {
                self->HandleRowToggled(index, state);
            }));
    }

    if (built) {
        ui::StackSlot nameSlot = ui::Auto;
        nameSlot.minSize = SaveContentNameColumnWidth;
        built = line.Value()->TryAddSlot(check.Value(), nameSlot);
    }

    if (built) {
        ui::StackSlot pathSlot = ui::Auto;
        pathSlot.before = SaveContentColumnGap;
        pathSlot.alignment = ui::StackAlignment::Center;
        built = line.Value()->TryAddSlot(path.Value(), pathSlot);
    }

    if (built) {
        ui::StackSlot slot = ui::Auto;
        slot.before = checks_.IsEmpty() ? SaveContentListGap : SaveContentRowGap;
        built = column.TryAddSlot(line.Value(), slot);
    }

    if (built) {
        built = checks_.TryPushBack(check.Value());
    }

    return built;
}

void ShellSaveContent::HandleRowToggled(usize index, ui::CheckState state) noexcept {
    if (index >= rows_.Size() || index >= checks_.Size()) {
        return;
    }

    const bool chosen = state == ui::CheckState::Checked;
    for (usize other = 0; other < rows_.Size() && other < checks_.Size(); ++other) {
        const bool linked = chosen ? ContainsAsset(rows_[index].first.View(), rows_[other].id)
                                   : ContainsAsset(rows_[other].first.View(), rows_[index].id);
        if (other != index && linked) {
            (void)checks_[other]->SetState(state);
        }
    }
}

void ShellSaveContent::HandleClosed(int32 result) noexcept {
    Continuation next = Move(pending_);
    if (result == static_cast<int32>(SaveContentButton::Save)) {
        SaveChosen(Move(next));
    } else if (result == static_cast<int32>(SaveContentButton::DontSave)) {
        Log::Info(LogEditorFramework, "Save Content: the dirty asset packages are not saved");
        next.ExecuteIfBound();
    } else {
        Log::Info(LogEditorFramework, "The Save Content prompt was canceled");
    }

    rows_.Clear();
    checks_.Clear();
}

void ShellSaveContent::SaveChosen(Continuation&& next) noexcept {
    Array<AssetId> chosen(allocator_);
    Result<void> saved = chosen.TryReserve(rows_.Size());
    for (usize index = 0; saved && index < rows_.Size() && index < checks_.Size(); ++index) {
        if (checks_[index]->GetState() == ui::CheckState::Checked) {
            saved = chosen.TryPushBack(rows_[index].id);
        }
    }

    if (!saved) {
        Log::Error(LogEditorFramework, "Out of memory while saving the chosen content");
        return;
    }

    SaveAssets(chosen.View(), {}, Move(next));
}

void ShellSaveContent::SaveAssets(Span<const AssetId> ids,
                                  Span<const EditorApprovedDrop> approvedDrops,
                                  Continuation&& next) noexcept {
    SaveContentFailure failure;
    Array<AssetId> refused(allocator_);
    if (auto saved = SaveSelected(ids, &failure, &refused, approvedDrops); !saved) {
        const StringView first = editing_.FailedFirstPath(failure.id, failure.diagnostic);
        Log::Error(LogEditorFramework,
                   "Save Content: '{Path}' could not be saved ({Error}, {Diagnostic}) while saving "
                   "'{Chosen}'; the operation is canceled",
                   first.IsEmpty() ? editing_.PathOf(failure.id) : first,
                   ErrorCodeName(failure.error), AssetDiagnosticName(failure.diagnostic.code),
                   editing_.PathOf(failure.id));
        ShowFailure(failure);
        return;
    }

    if (!refused.IsEmpty()) {
        AskMissing(refused.View(), failure, Move(next));
        return;
    }

    Log::Info(LogEditorFramework, "Save Content: saved {Count} asset packages", ids.Size());
    next.ExecuteIfBound();
}

void ShellSaveContent::AskMissing(Span<const AssetId> refused, const SaveContentFailure& failure,
                                  Continuation&& next) noexcept {
    // 열린 물음의 답을 기다리는 일을 덮어쓰지 않는다.
    if (missing_ != nullptr && missing_->IsPrompting()) {
        Log::Info(LogEditorFramework,
                  "The missing references prompt is already open; the request is ignored");
        return;
    }

    Result<void> asked = Result<void>::Failure(ErrorCode::NotReady);
    if (missing_ != nullptr && anchor_) {
        pendingMissing_ = Move(next);
        ShellSaveContent* self = this;
        asked = missing_->Ask(*anchor_, refused,
                              ShellMissingReferences::SaveCallback::CreateLambda(
                                  [self](const MissingReferencesAnswer& answer) noexcept {
                                      self->HandleMissingAnswer(answer);
                                  }),
                              ShellMissingReferences::CancelCallback::CreateLambda(
                                  [self]() noexcept { self->pendingMissing_ = {}; }));
    }

    if (!asked) {
        pendingMissing_ = {};
        ShowFailure(failure);
    }
}

void ShellSaveContent::HandleMissingAnswer(const MissingReferencesAnswer& answer) noexcept {
    Continuation next = Move(pendingMissing_);
    if (!answer.isComplete) {
        Log::Info(LogEditorFramework,
                  "Save Content: some assets have empty references that must be assigned before "
                  "saving; the operation is canceled");
        next = {};
    }

    SaveAssets(answer.assets, answer.drops, Move(next));
}

Text SaveContentFailureText(StringView name, StringView first,
                            const SaveContentFailure& failure) noexcept {
    const Text error = Text::FromValue(ErrorCodeName(failure.error));
    const Text diagnostic = Text::FromValue(AssetDiagnosticName(failure.diagnostic.code));
    // 패턴이 쓰지 않는 인자를 넘기면 Text::Format이 멈춘다. Other는 그것을 쓰는 글에만 넘긴다.
    return first.IsEmpty()
               ? Text::Format(SaveContentFailedText, {{"Name", Text::FromValue(name)},
                                                      {"Error", error},
                                                      {"Diagnostic", diagnostic}})
               : Text::Format(SaveContentFirstFailedText, {{"Name", Text::FromValue(name)},
                                                           {"Other", Text::FromValue(first)},
                                                           {"Error", error},
                                                           {"Diagnostic", diagnostic}});
}

void ShellSaveContent::ShowFailure(const SaveContentFailure& failure) noexcept {
    if (!anchor_) {
        return;
    }

    const StringView first = editing_.FailedFirstPath(failure.id, failure.diagnostic);
    const Text message = SaveContentFailureText(editing_.PathOf(failure.id), first, failure);
    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(
        allocator_, allocator_, shaper_,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    Result<void> shown = dialog ? Result<void>::Success() : Result<void>::Failure(dialog.Error());
    if (shown) {
        shown = dialog.Value()->Initialize({.category = ui::AppMessageCategory::Error,
                                            .type = ui::AppMessageType::Ok,
                                            .message = message.Clone(),
                                            .title = SaveContentFailedTitleText});
    }

    if (shown) {
        failureDialog_ = dialog.Value();
        shown = failureDialog_->Show(*anchor_, ui::MessageDialog::ResultCallback::CreateLambda(
                                                   [](ui::AppReturnType) noexcept {}));
    }

    if (!shown) {
        Log::Warning(LogEditorFramework,
                     "The Save Content failure message could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor
