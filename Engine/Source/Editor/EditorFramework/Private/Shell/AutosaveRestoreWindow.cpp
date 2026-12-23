#include "AutosaveRestoreWindow.h"

#include "ShellAutosave.h"
#include "ShellLevels.h"
#include "ShellTimeText.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace {

// 창 글이다(32장 STD144 — UE PackageRestore "Restore Packages"를 Rocks 용어 에셋으로).
constexpr TextLiteral RestoreTitleText = Loc("Shell.AutosaveRestore.Title", "Restore Assets");
constexpr TextLiteral RestoreMessageText =
    Loc("Shell.AutosaveRestore.Message",
        "Rocks Strata did not shut down cleanly, and the following assets have autosaved copies. "
        "Restore them from the autosaved copies? Restored assets open with unsaved changes; the "
        "assets you do not select are discarded.");
constexpr TextLiteral RestoreAssetHeaderText = Loc("Shell.AutosaveRestore.Asset", "Asset");
constexpr TextLiteral RestoreSavedHeaderText = Loc("Shell.AutosaveRestore.Saved", "Autosaved");
constexpr TextLiteral RestoreNewAssetText = Loc("Shell.AutosaveRestore.NewAsset", "New asset");
constexpr TextLiteral RestoreSelectedText =
    Loc("Shell.AutosaveRestore.RestoreSelected", "Restore Selected");
constexpr TextLiteral RestoreSkipText = Loc("Shell.AutosaveRestore.Skip", "Skip Restore");
constexpr TextLiteral RestoreFailedTitleText =
    Loc("Shell.AutosaveRestore.FailedTitle", "Failed to restore assets");
constexpr TextLiteral RestoreFailedListText = Loc(
    "Shell.AutosaveRestore.FailedList", "The following assets could not be restored:\n{Assets}");
constexpr TextLiteral RestoreFailedErrorText =
    Loc("Shell.AutosaveRestore.FailedError",
        "The autosaved assets could not be restored ({Error}). They are offered again the next "
        "time Rocks Strata starts.");

// 본문 문단 사이·목록 행 사이·칸 사이 간격이다(다시 빌드 창과 같은 결).
constexpr float RestoreSectionGap = 12.0f;
constexpr float RestoreRowGap = 2.0f;
constexpr float RestoreColumnGap = 16.0f;

// 열 머리·자동 저장 시각·상태 글은 흐린 글자다.
void MakeSubdued(ui::TextLabel& label) noexcept {
    label.SetColor(ui::ColorRef{.source = ui::ColorSource::SubduedForeground,
                                .slot = ui::ThemeSlot::White,
                                .value = LinearColor{1, 1, 1, 1}});
}

} // namespace

AutosaveRestoreWindow::AutosaveRestoreWindow(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                             ShellAutosave* autosave, ShellLevels* levels) noexcept
    : allocator_(allocator), shaper_(Move(shaper)), autosave_(autosave), levels_(levels),
      rows_(allocator), checks_(allocator), report_(allocator) {
}

AutosaveRestoreWindow::~AutosaveRestoreWindow() noexcept {
    Detach();
}

void AutosaveRestoreWindow::Attach(ui::Element& anchor) noexcept {
    anchor_ = &anchor;
}

void AutosaveRestoreWindow::Detach() noexcept {
    detaching_ = true;
    if (dialog_ && dialog_->IsOpen()) {
        (void)dialog_->Close();
    }

    if (failure_ && failure_->IsOpen()) {
        (void)failure_->Close();
    }

    detaching_ = false;
    anchor_ = nullptr;
}

void AutosaveRestoreWindow::Tick() noexcept {
    if (tried_ || anchor_ == nullptr || autosave_ == nullptr) {
        return;
    }

    tried_ = true;
    if (!autosave_->HasPendingRestore()) {
        return;
    }

    Array<AutosaveRestoreRow> rows(allocator_);
    Result<void> opened = autosave_->RestoreRows(rows);
    if (opened && rows.IsEmpty()) {
        return;
    }

    if (opened) {
        opened = Open(Move(rows), false);
    }

    if (!opened) {
        Log::Error(LogEditorFramework,
                   "The autosave restore window could not be opened ({Error}); the autosaved "
                   "assets are offered again next time",
                   ErrorCodeName(opened.Error()));
        autosave_->DeferRestore();
    }
}

Result<void> AutosaveRestoreWindow::Open(Array<AutosaveRestoreRow>&& rows, bool preview) noexcept {
    if (IsOpen()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (rows.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (anchor_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    rows_ = Move(rows);
    preview_ = preview;
    checks_.Clear();
    auto content = BuildContent();
    if (!content) {
        return Result<void>::Failure(content.Error());
    }

    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    if (!dialog) {
        return Result<void>::Failure(dialog.Error());
    }

    AutosaveRestoreWindow* self = this;
    ui::CustomDialogButton buttons[] = {
        {.text = RestoreSelectedText, .role = ui::CustomDialogButtonRole::Confirm, .primary = true},
        {.text = RestoreSkipText}};
    Result<void> shown = dialog.Value()->Initialize({.title = RestoreTitleText,
                                                     .content = content.Value(),
                                                     .buttons = buttons,
                                                     .useScrollBox = true,
                                                     .autoCloseOnButtonPress = true});
    if (shown) {
        dialog_ = dialog.Value();
        shown = dialog_->Show(*anchor_,
                              ui::CustomDialog::ClosedCallback::CreateLambda(
                                  [self](int32 result) noexcept { self->HandleClosed(result); }));
    }

    if (!shown) {
        dialog_.Reset();
        return shown;
    }

    Log::Info(LogEditorFramework, "The autosave restore window is open with {Count} assets{Mode}",
              rows_.Size(), preview_ ? StringView(" (preview)") : StringView());
    return Result<void>::Success();
}

bool AutosaveRestoreWindow::IsOpen() const noexcept {
    return dialog_ && dialog_->IsOpen();
}

bool AutosaveRestoreWindow::IsSelected(usize index) const noexcept {
    return index < checks_.Size() && checks_[index]->GetState() == ui::CheckState::Checked;
}

Result<void> AutosaveRestoreWindow::SetSelected(usize index, bool selected) noexcept {
    if (index >= checks_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return checks_[index]->SetState(selected ? ui::CheckState::Checked : ui::CheckState::Unchecked);
}

Result<void> AutosaveRestoreWindow::Choose(int32 result) noexcept {
    if (!IsOpen()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return dialog_->Close(result);
}

Result<SharedPtr<ui::Element>> AutosaveRestoreWindow::BuildContent() noexcept {
    using Out = Result<SharedPtr<ui::Element>>;
    auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!column) {
        return Out::Failure(column.Error());
    }

    auto message = ui::MakePlainLabel(allocator_, shaper_, RestoreMessageText, ui::NormalFontSize);
    if (!message) {
        return Out::Failure(message.Error());
    }

    Result<void> built =
        message.Value()->SetLayoutOptions(WrapWidth, text::TextAlignment::Left, true);
    if (built) {
        built = column.Value()->TryAddSlot(message.Value(), ui::Auto);
    }

    // 열 머리다(고르기 칸 자리는 경로 칸이 품는다).
    if (built) {
        built = AddRow(*column.Value(), nullptr);
    }

    for (usize index = 0; built && index < rows_.Size(); ++index) {
        built = AddRow(*column.Value(), &rows_[index]);
    }

    if (!built) {
        return Out::Failure(built.Error());
    }

    return Out::Success(column.Value());
}

Result<void> AutosaveRestoreWindow::AddRow(ui::VerticalStack& column,
                                           const AutosaveRestoreRow* row) noexcept {
    const bool header = row == nullptr;
    auto line = SharedPtr<ui::HorizontalStack>::TryMake(allocator_, allocator_);
    if (!line) {
        return Result<void>::Failure(line.Error());
    }

    auto path = ui::MakePlainLabel(allocator_, shaper_,
                                   header ? Text(RestoreAssetHeaderText)
                                          : Text::FromValue(row->path.View()),
                                   ui::NormalFontSize);
    StringBuilder<> time(allocator_);
    Result<void> built = path ? Result<void>::Success() : Result<void>::Failure(path.Error());
    if (built && !header) {
        built = AppendShellLocalMinute(time, row->savedAt);
    }

    if (!built) {
        return built;
    }

    auto saved = ui::MakePlainLabel(
        allocator_, shaper_, header ? Text(RestoreSavedHeaderText) : Text::FromValue(time.View()),
        ui::NormalFontSize);
    auto state = ui::MakePlainLabel(allocator_, shaper_,
                                    !header && row->newAsset ? Text(RestoreNewAssetText)
                                                             : Text::FromValue(StringView()),
                                    ui::NormalFontSize);
    if (!saved || !state) {
        return Result<void>::Failure(!saved ? saved.Error() : state.Error());
    }

    MakeSubdued(*saved.Value());
    MakeSubdued(*state.Value());
    ui::StackSlot pathSlot = ui::Auto;
    pathSlot.minSize = PathColumnWidth;
    pathSlot.alignment = ui::StackAlignment::Center;
    ui::StackSlot gapSlot = ui::Auto;
    gapSlot.before = RestoreColumnGap;
    // 체크 상자 줄이 글보다 높다 — 세 칸의 글 높이를 맞춘다.
    gapSlot.alignment = ui::StackAlignment::Center;
    if (header) {
        MakeSubdued(*path.Value());
        built = line.Value()->TryAddSlot(path.Value(), pathSlot);
    } else {
        // 경로 글이 고르기 칸의 레이블이다(글을 눌러도 고른다 — 처음 켜짐).
        auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
        if (!check) {
            return Result<void>::Failure(check.Error());
        }

        built = check.Value()->AddLabel(path.Value());
        if (built) {
            built = check.Value()->SetState(ui::CheckState::Checked);
        }

        if (built) {
            built = line.Value()->TryAddSlot(check.Value(), pathSlot);
        }

        if (built) {
            built = checks_.TryPushBack(check.Value());
        }
    }

    if (built) {
        built = line.Value()->TryAddSlot(saved.Value(), gapSlot);
    }

    if (built) {
        built = line.Value()->TryAddSlot(state.Value(), gapSlot);
    }

    if (built) {
        ui::StackSlot slot = ui::Auto;
        slot.before = header ? RestoreSectionGap : RestoreRowGap;
        built = column.TryAddSlot(line.Value(), slot);
    }

    return built;
}

void AutosaveRestoreWindow::HandleClosed(int32 result) noexcept {
    if (detaching_) {
        if (!preview_ && autosave_ != nullptr) {
            autosave_->DeferRestore();
        }

        return;
    }

    if (preview_ || autosave_ == nullptr) {
        Log::Info(LogEditorFramework, "The autosave restore preview closed ({Result})", result);
        return;
    }

    switch (result) {
    case RestoreButton:
        ApplyChosen();
        return;
    case SkipButton:
        if (auto skipped = autosave_->SkipRestore(); !skipped) {
            Log::Error(LogEditorFramework, "The autosaved assets could not be discarded ({Error})",
                       ErrorCodeName(skipped.Error()));
            ShowFailure(Text::Format(RestoreFailedErrorText,
                                     {{"Error", Text::FromValue(ErrorCodeName(skipped.Error()))}}));
        }

        return;
    default:
        autosave_->DeferRestore();
        return;
    }
}

void AutosaveRestoreWindow::ApplyChosen() noexcept {
    Array<AssetId> chosen(allocator_);
    Result<void> applied = chosen.TryReserve(rows_.Size());
    for (usize index = 0; applied && index < rows_.Size(); ++index) {
        if (IsSelected(index)) {
            (void)chosen.TryPushBack(rows_[index].asset);
        }
    }

    if (applied) {
        applied = autosave_->ApplyRestore(chosen.View(), report_);
    }

    if (!applied) {
        Log::Error(LogEditorFramework, "The autosaved assets could not be restored ({Error})",
                   ErrorCodeName(applied.Error()));
        ShowFailure(Text::Format(RestoreFailedErrorText,
                                 {{"Error", Text::FromValue(ErrorCodeName(applied.Error()))}}));
        return;
    }

    // 복구한 첫 레벨을 레벨 편집기로 연다(STD145 — 실패는 ShellLevels가 오류 창으로 알린다).
    if (!report_.firstLevel.IsNull() && levels_ != nullptr) {
        (void)levels_->OpenLevel(report_.firstLevel);
    }

    if (report_.failures.IsEmpty()) {
        return;
    }

    StringBuilder<> lines(allocator_);
    Result<void> listed = Result<void>::Success();
    for (usize index = 0; listed && index < report_.failures.Size(); ++index) {
        const AutosaveRestoreFailure& failure = report_.failures[index];
        listed =
            lines.TryAppendFormat("{}{} ({}, {})", index == 0 ? "" : "\n", failure.path.View(),
                                  ErrorCodeName(failure.error), AssetDiagnosticName(failure.code));
    }

    if (!listed) {
        Log::Warning(LogEditorFramework, "The restore failure list could not be built ({Error})",
                     ErrorCodeName(listed.Error()));
        return;
    }

    ShowFailure(Text::Format(RestoreFailedListText, {{"Assets", Text::FromValue(lines.View())}}));
}

void AutosaveRestoreWindow::ShowFailure(const Text& message) noexcept {
    if (anchor_ == nullptr) {
        return;
    }

    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(
        allocator_, allocator_, shaper_,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    Result<void> shown = dialog ? Result<void>::Success() : Result<void>::Failure(dialog.Error());
    if (shown) {
        shown = dialog.Value()->Initialize({.category = ui::AppMessageCategory::Warning,
                                            .type = ui::AppMessageType::Ok,
                                            .message = message.Clone(),
                                            .title = RestoreFailedTitleText});
    }

    if (shown) {
        failure_ = dialog.Value();
        shown = failure_->Show(*anchor_, ui::MessageDialog::ResultCallback::CreateLambda(
                                             [](ui::AppReturnType) noexcept {}));
    }

    if (!shown) {
        Log::Warning(LogEditorFramework, "The restore failure message could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

} // namespace rocks::editor
