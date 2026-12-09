#include "ShellLevels.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <Localization/Loc.h>
#include <PlatformWindow/Clipboard.h>
#include <PlatformWindow/Window.h>
#include <ToolElements/Dialogs/CustomDialog.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Menus/MakeCommandAction.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiWindowHost/Window/UiWindowSet.h>

namespace rocks::editor {

namespace {

// 명령 번호다(ShellLevels::CommandDomain과 GUID를 이룬다).
constexpr uint64 SaveLevelCommandIndex = 1;
constexpr uint64 UndoCommandIndex = 2;
constexpr uint64 RedoCommandIndex = 3;

constexpr Guid SaveLevelCommand{ShellLevels::CommandDomain, SaveLevelCommandIndex};
constexpr Guid UndoCommand{ShellLevels::CommandDomain, UndoCommandIndex};
constexpr Guid RedoCommand{ShellLevels::CommandDomain, RedoCommandIndex};

// 명령 정의의 이름·설명이다(단축키 표 — 영어 식별 문자열, 화면 글은 아래 Loc 문구).
constexpr StringView CommandCategory = "Level Editor";

// 저장 물음 단추 번호다(CustomDialog 결과).
constexpr int32 PromptSaveButton = 0;
constexpr int32 PromptDiscardButton = 1;

// 창 제목의 이름 앞 구분과 dirty 표지다(레벨 이름은 경로 마지막 칸).
constexpr StringView TitleSeparator = " - ";
constexpr StringView TitleDirtyMark = "*";

constexpr TextLiteral SaveLevelText = Loc("Strata.Levels.Menu.Save", "Save Current Level");
constexpr TextLiteral SaveLevelToolTipText =
    Loc("Strata.Levels.Menu.Save.ToolTip", "Saves the open level");
constexpr TextLiteral UndoText = Loc("Strata.Levels.Menu.Undo", "Undo");
constexpr TextLiteral UndoTitleText = Loc("Strata.Levels.Menu.UndoTitle", "Undo {Title}");
constexpr TextLiteral RedoText = Loc("Strata.Levels.Menu.Redo", "Redo");
constexpr TextLiteral RedoTitleText = Loc("Strata.Levels.Menu.RedoTitle", "Redo {Title}");
constexpr TextLiteral PromptTitleText = Loc("Strata.Levels.Prompt.Title", "Save Changes");
constexpr TextLiteral PromptMessageText =
    Loc("Strata.Levels.Prompt.Message", "Save changes to ''{Name}''?");
constexpr TextLiteral PromptSaveText = Loc("Strata.Levels.Prompt.Save", "Save");
constexpr TextLiteral PromptDiscardText = Loc("Strata.Levels.Prompt.Discard", "Don''t Save");
constexpr TextLiteral PromptCancelText = Loc("Strata.Levels.Prompt.Cancel", "Cancel");
constexpr TextLiteral ErrorTitleText = Loc("Strata.Levels.Error.Title", "Level");
constexpr TextLiteral OpenFailedText =
    Loc("Strata.Levels.Error.Open", "The level could not be opened ({Error}, {Diagnostic}).");
constexpr TextLiteral SaveFailedText =
    Loc("Strata.Levels.Error.Save", "The level could not be saved ({Error}, {Diagnostic}).");

// 실패 문구다(오류 코드와 진단 코드 이름).
Text FailureText(const TextLiteral& pattern, ErrorCode error,
                 const AssetDiagnostic& diagnostic) noexcept {
    return Text::Format(pattern,
                        {{"Error", Text::FromValue(ErrorCodeName(error))},
                         {"Diagnostic", Text::FromValue(AssetDiagnosticName(diagnostic.code))}});
}

// 명령 질의를 메뉴 동작으로 옮긴다(글은 메뉴가 따로 받는다).
ui::MenuAction MenuActionOf(const ui::CommandList& commands, Guid id,
                            const Text& toolTip) noexcept {
    ui::CommandDelegates delegates = ui::MakeCommandAction(commands, id);
    return ui::MenuAction{.execute = Move(delegates.execute),
                          .canExecute = Move(delegates.canExecute),
                          .toolTip = toolTip.Clone()};
}

// 명령의 첫 단축키다(메뉴 표시).
ui::KeyChord ShortcutOf(const ui::CommandList& commands, Guid id) noexcept {
    const ui::CommandInfo* info = commands.Definitions().Find(id);
    return info != nullptr ? ui::FirstValidChord(commands.Bindings().Chords(*info))
                           : ui::KeyChord{};
}

// 기록부 다음 제목이 있으면 "Undo <제목>", 없으면 "Undo"다.
Text StepText(const TextLiteral& plain, const TextLiteral& titled, StringView title) noexcept {
    if (title.IsEmpty()) {
        return plain;
    }

    return Text::Format(titled, {{"Title", Text::FromValue(title)}});
}

} // namespace

ShellLevels::ShellLevels(Allocator& allocator, ShellAssets& assets,
                         SharedPtr<ui::TextShaper> shaper) noexcept
    : allocator_(allocator), assets_(assets), shaper_(Move(shaper)),
      session_(allocator, {.assets = &assets.Session(), .types = &assets.Types()}),
      commandSet_(allocator), bindings_(allocator), title_(allocator) {
    // 에셋 흐름(삭제·이름 바꾸기·임포트 교체)이 열린 레벨 패키지를 세션 쪽으로 닫는다(24.4절).
    assets_.Session().SetPackageCloser(&session_);
}

ShellLevels::~ShellLevels() noexcept {
    pending_ = {};
    if (prompt_ && prompt_->IsOpen()) {
        (void)prompt_->Close();
    }

    if (message_ && message_->IsOpen()) {
        (void)message_->Close();
    }

    opener_.Reset();
    if (auto app = app_.Lock(); app && *app && commands_) {
        (*app)->RemoveWindowCommands(*commands_);
    }

    // 나가기에서 Don't Save를 골랐으면 버린다(경고 없이 — 사용자가 고른 것이다). 물음 없이 끝나는
    // 경로(self-test·창 실패)는 세션 소멸자가 Warning을 남기는 대신 여기서 남긴다.
    if (session_.IsOpen()) {
        if (session_.IsDirty() && !exitConfirmed_) {
            Log::Warning(LogEditorFramework,
                         "The shell is ending with unsaved level changes; they are discarded");
        }

        if (auto closed = session_.Close(true); !closed) {
            Log::Warning(LogEditorFramework, "The level could not be closed at shutdown ({Error})",
                         ErrorCodeName(closed.Error()));
        }
    }

    assets_.Session().SetPackageCloser(nullptr);
}

Result<void> ShellLevels::Initialize() noexcept {
    if (commands_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto list = SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, commandSet_, bindings_);
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    auto added = commandSet_.Add(
        SaveLevelCommand, "Save Current Level", "Saves the open level",
        {.primary = {.key = input::Key::S, .control = true}, .secondary = {}}, CommandCategory);
    if (added) {
        added = commandSet_.Add(
            UndoCommand, "Undo", "Undoes the last level edit",
            {.primary = {.key = input::Key::Z, .control = true}, .secondary = {}}, CommandCategory);
    }

    if (added) {
        added = commandSet_.Add(
            RedoCommand, "Redo", "Redoes the last undone level edit",
            {.primary = {.key = input::Key::Y, .control = true}, .secondary = {}}, CommandCategory);
    }

    ShellLevels* self = this;
    if (added) {
        added = list.Value()->Map(SaveLevelCommand,
                                  {.execute = Delegate<void()>::CreateLambda(
                                       [self]() noexcept { (void)self->SaveLevel(); }),
                                   .canExecute = Delegate<bool()>::CreateLambda(
                                       [self]() noexcept { return self->CanSave(); })});
    }

    if (added) {
        added = list.Value()->Map(
            UndoCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Undo(); }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanUndo(); })});
    }

    if (added) {
        added = list.Value()->Map(
            RedoCommand,
            {.execute = Delegate<void()>::CreateLambda([self]() noexcept { self->Redo(); }),
             .canExecute =
                 Delegate<bool()>::CreateLambda([self]() noexcept { return self->CanRedo(); })});
    }

    if (!added) {
        return added;
    }

    commands_ = Move(list.Value());
    return Result<void>::Success();
}

Result<void> ShellLevels::RegisterOpener(AssetOpenRegistry& openers) noexcept {
    ShellLevels* self = this;
    auto token = openers.Register({.type = GeneratedType<LevelAsset>::Id(),
                                   .open = AssetOpener::CreateLambda(
                                       [self](AssetId id) noexcept { return self->OpenLevel(id); }),
                                   .lease = {}});
    if (!token) {
        return Result<void>::Failure(token.Error());
    }

    opener_ = Move(token.Value());
    return Result<void>::Success();
}

Result<void> ShellLevels::AttachCommands(ui::Application& app) noexcept {
    if (!commands_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (app_.Lock()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto weak = app.WeakContext();
    if (!weak) {
        return Result<void>::Failure(weak.Error());
    }

    if (auto added = app.AddWindowCommands(commands_); !added) {
        return added;
    }

    app_ = Move(weak.Value());
    return Result<void>::Success();
}

void ShellLevels::AttachWindow(ui::UiWindowSet& windows, ui::UiWindow& primary,
                               const SharedPtr<ui::Element>& anchor) noexcept {
    windows_ = &windows;
    primary_ = &primary;
    anchor_ = anchor;
    titled_ = false;
}

void ShellLevels::DetachWindow() noexcept {
    pending_ = {};
    windows_ = nullptr;
    primary_ = nullptr;
    anchor_.Reset();
}

void ShellLevels::Tick() noexcept {
    if (windows_ == nullptr || primary_ == nullptr) {
        return;
    }

    const bool dirty = session_.IsDirty();
    if (titled_ && titleGeneration_ == session_.Generation() && titleDirty_ == dirty) {
        return;
    }

    String title(allocator_);
    if (auto built = BuildTitle(title); !built) {
        Log::Warning(LogEditorFramework, "The window title could not be built ({Error})",
                     ErrorCodeName(built.Error()));
        return;
    }

    // 같은 상태를 다시 묻지 않게 실패해도 상태를 기억한다(원인은 남긴다).
    titled_ = true;
    titleGeneration_ = session_.Generation();
    titleDirty_ = dirty;
    if (title.View() == title_.View()) {
        return;
    }

    if (auto set = windows_->SetTitle(*primary_, Text::FromValue(title.View())); !set) {
        Log::Warning(LogEditorFramework, "The window title could not be set ({Error})",
                     ErrorCodeName(set.Error()));
        return;
    }

    title_ = Move(title);
}

bool ShellLevels::RequestExit() noexcept {
    if (exitConfirmed_ || !session_.IsOpen() || !session_.IsDirty()) {
        return true;
    }

    ShellLevels* self = this;
    ConfirmDiscard(Continuation::CreateLambda([self]() noexcept {
        self->exitConfirmed_ = true;
        if (self->primary_ != nullptr) {
            self->primary_->NativeWindow().RequestClose();
        }
    }));
    return false;
}

Result<void> ShellLevels::OpenLevel(AssetId id) noexcept {
    if (session_.IsOpen() && session_.LevelId() == id) {
        return Result<void>::Success();
    }

    if (session_.IsOpen() && session_.IsDirty()) {
        ShellLevels* self = this;
        ConfirmDiscard(Continuation::CreateLambda([self, id]() noexcept {
            // 물음에서 버리기를 골랐거나 저장했다 — 버리고 연다(실패는 OpenLevel이 알린다).
            if (auto closed = self->session_.Close(true); !closed) {
                Log::Warning(LogEditorFramework, "The open level could not be closed ({Error})",
                             ErrorCodeName(closed.Error()));
                return;
            }

            (void)self->OpenLevel(id);
        }));
        return Result<void>::Success();
    }

    AssetDiagnostic failure;
    auto opened = session_.Open(id, &failure);
    if (!opened) {
        Log::Error(LogEditorFramework, "The level could not be opened ({Error}, {Diagnostic})",
                   ErrorCodeName(opened.Error()), AssetDiagnosticName(failure.code));
        ShowError(FailureText(OpenFailedText, opened.Error(), failure));
        return opened;
    }

    return Result<void>::Success();
}

bool ShellLevels::SaveLevel() noexcept {
    if (!session_.IsOpen()) {
        return false;
    }

    AssetDiagnostic failure;
    auto saved = session_.Save(&failure);
    if (!saved) {
        Log::Error(LogEditorFramework, "The level could not be saved ({Error}, {Diagnostic})",
                   ErrorCodeName(saved.Error()), AssetDiagnosticName(failure.code));
        ShowError(FailureText(SaveFailedText, saved.Error(), failure));
        return false;
    }

    return true;
}

void ShellLevels::Undo() noexcept {
    Step(true);
}

void ShellLevels::Redo() noexcept {
    Step(false);
}

void ShellLevels::Step(bool undo) noexcept {
    WorldDocument* document = session_.Document();
    if (document == nullptr) {
        return;
    }

    const CommandHeader header{.requestId = ++requestId_, .document = document->Id()};
    const CommandResult result =
        undo ? session_.Commands().Undo(header) : session_.Commands().Redo(header);
    if (result.status != CommandStatus::Success) {
        Log::Warning(LogEditorFramework, "The level {Step} failed ({Error})",
                     StringView(undo ? "undo" : "redo"), ErrorCodeName(result.error));
    }
}

bool ShellLevels::CanSave() const noexcept {
    return session_.IsOpen() && session_.IsDirty() && !session_.IsReadOnly();
}

bool ShellLevels::CanUndo() const noexcept {
    const WorldDocument* document = session_.Document();
    return document != nullptr && document->History().CanUndo().allowed;
}

bool ShellLevels::CanRedo() const noexcept {
    const WorldDocument* document = session_.Document();
    return document != nullptr && document->History().CanRedo().allowed;
}

void ShellLevels::AddFileEntries(ui::MenuBuilder& menu) const noexcept {
    if (!commands_) {
        return;
    }

    menu.AddEntry(SaveLevelText, MenuActionOf(*commands_, SaveLevelCommand, SaveLevelToolTipText),
                  ShortcutOf(*commands_, SaveLevelCommand));
}

void ShellLevels::AddEditEntries(ui::MenuBuilder& menu) const noexcept {
    if (!commands_) {
        return;
    }

    const WorldDocument* document = session_.Document();
    const StringView undoTitle = document != nullptr ? document->History().NextUndoTitle() : "";
    const StringView redoTitle = document != nullptr ? document->History().NextRedoTitle() : "";
    menu.AddEntry(StepText(UndoText, UndoTitleText, undoTitle),
                  MenuActionOf(*commands_, UndoCommand, Text()),
                  ShortcutOf(*commands_, UndoCommand));
    menu.AddEntry(StepText(RedoText, RedoTitleText, redoTitle),
                  MenuActionOf(*commands_, RedoCommand, Text()),
                  ShortcutOf(*commands_, RedoCommand));
}

bool ShellLevels::IsPrompting() const noexcept {
    return prompt_ && prompt_->IsOpen();
}

void ShellLevels::ConfirmDiscard(Continuation&& next) noexcept {
    if (!session_.IsOpen() || !session_.IsDirty()) {
        next.ExecuteIfBound();
        return;
    }

    if (IsPrompting()) {
        Log::Info(LogEditorFramework, "A save prompt is already open; the request is ignored");
        return;
    }

    if (!anchor_) {
        // 물을 창이 없으면 버리지 않는다(창 밖 경로 — 계약 위반).
        Log::Error(LogEditorFramework, "The save prompt has no window; the request is canceled");
        return;
    }

    String name(allocator_);
    Result<void> shown = LevelName(name);
    auto dialog = SharedPtr<ui::CustomDialog>::TryMake(allocator_, allocator_, shaper_);
    if (shown && !dialog) {
        shown = Result<void>::Failure(dialog.Error());
    }

    SharedPtr<ui::TextLabel> body;
    if (shown) {
        auto label = ui::MakePlainLabel(
            allocator_, shaper_,
            Text::Format(PromptMessageText, {{"Name", Text::FromValue(name.View())}}),
            ui::NormalFontSize);
        if (label) {
            body = label.Value();
        } else {
            shown = Result<void>::Failure(label.Error());
        }
    }

    if (shown) {
        ui::CustomDialogButton buttons[] = {
            {.text = PromptSaveText,
             .role = ui::CustomDialogButtonRole::Confirm,
             .primary = true,
             .enabled = !session_.IsReadOnly()},
            {.text = PromptDiscardText},
            {.text = PromptCancelText, .role = ui::CustomDialogButtonRole::Cancel}};
        shown = dialog.Value()->Initialize(
            {.title = PromptTitleText, .content = body, .buttons = buttons});
    }

    if (shown) {
        pending_ = Move(next);
        prompt_ = dialog.Value();
        ShellLevels* self = this;
        shown = prompt_->Show(
            *anchor_, ui::CustomDialog::ClosedCallback::CreateLambda(
                          [self](int32 result) noexcept { self->HandlePromptClosed(result); }));
        if (!shown) {
            pending_ = {};
            prompt_.Reset();
        }
    }

    if (!shown) {
        // 묻지 못한 변경은 버리지 않는다.
        Log::Warning(LogEditorFramework, "The save prompt could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

void ShellLevels::HandlePromptClosed(int32 result) noexcept {
    Continuation next = Move(pending_);
    if (result == PromptSaveButton) {
        if (!SaveLevel()) {
            return;
        }
    } else if (result != PromptDiscardButton) {
        Log::Info(LogEditorFramework, "The save prompt was canceled");
        return;
    }

    next.ExecuteIfBound();
}

void ShellLevels::ShowError(const Text& message) noexcept {
    if (!anchor_) {
        return;
    }

    if (message_ && message_->IsOpen()) {
        (void)message_->Close();
    }

    auto dialog = SharedPtr<ui::MessageDialog>::TryMake(
        allocator_, allocator_, shaper_,
        ui::Platform{.readClipboardText = &platform::ReadClipboardText,
                     .writeClipboardText = &platform::WriteClipboardText});
    Result<void> shown = dialog ? Result<void>::Success() : Result<void>::Failure(dialog.Error());
    if (shown) {
        shown = dialog.Value()->Initialize({.category = ui::AppMessageCategory::Error,
                                            .type = ui::AppMessageType::Ok,
                                            .message = message.Clone(),
                                            .title = ErrorTitleText});
    }

    if (shown) {
        message_ = dialog.Value();
        shown = message_->Show(*anchor_, ui::MessageDialog::ResultCallback::CreateLambda(
                                             [](ui::AppReturnType) noexcept {}));
    }

    if (!shown) {
        Log::Warning(LogEditorFramework, "The level error message could not be shown ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

Result<void> ShellLevels::BuildTitle(String& out) const noexcept {
    out.Clear();
    if (auto added = out.TryAppend(ShellProductTitle); !added) {
        return added;
    }

    if (!session_.IsOpen()) {
        return Result<void>::Success();
    }

    String name(allocator_);
    if (auto named = LevelName(name); !named) {
        return named;
    }

    auto added = out.TryAppend(TitleSeparator);
    if (added) {
        added = out.TryAppend(name.View());
    }

    if (added && session_.IsDirty()) {
        added = out.TryAppend(TitleDirtyMark);
    }

    return added;
}

Result<void> ShellLevels::LevelName(String& out) const noexcept {
    out.Clear();
    String path(allocator_);
    if (!session_.LevelPath(path)) {
        return Result<void>::Success();
    }

    auto parsed = ParseLogicalPath(allocator_, path.View());
    if (!parsed) {
        // 색인에 있는 경로는 늘 검증한 경로다(계약 위반) — 원인을 남기고 경로 전체를 보인다.
        Log::Warning(LogEditorFramework, "The level path could not be parsed ({Error}): {Path}",
                     ErrorCodeName(parsed.Error()), path.View());
        return out.TryAppend(path.View());
    }

    return out.TryAppend(parsed.Value().Name());
}

} // namespace rocks::editor
