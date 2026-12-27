#include "LevelScriptWait.h"

#include "../LevelEditorLog.h"
#include "LevelScriptNotice.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <Localization/Loc.h>
#include <Localization/TextContext.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Text/CommonText.h>

namespace rocks::editor {

namespace level_script_wait_file {

namespace {

constexpr TextLiteral CompileFailedText =
    Loc("LevelEditor.LevelScript.CompileFailed",
        "The Sparks scripts do not compile. Fix the errors and save.");
constexpr TextLiteral CancelledText =
    Loc("LevelEditor.LevelScript.CompileCancelled",
        "The Sparks compile was cancelled. Save a script to compile again.");
constexpr TextLiteral RefusedText =
    Loc("LevelEditor.LevelScript.Refused",
        "The compiled scripts could not be applied. The Output Log has the reason.");
constexpr TextLiteral BlockedText =
    Loc("LevelEditor.LevelScript.Blocked", "Reopen the level to apply the compiled scripts.");

// 알림은 사라지므로 끝난 까닭을 로그에도 남긴다.
void LogFailure(const Text& title, const Text& reason) noexcept {
    auto what = ResolveText(title, TextContextSnapshot::Source());
    auto why = ResolveText(reason, TextContextSnapshot::Source());
    Log::Warning(LogLevelEditor, "{Problem}: {Reason}",
                 what ? what.Value().value.View() : title.SourcePattern(),
                 why ? why.Value().value.View() : reason.SourcePattern());
}

void WarnNotice(const Result<void>& result) noexcept {
    if (!result) {
        Log::Warning(LogLevelEditor, "The level script notification could not change ({Error})",
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace level_script_wait_file

using namespace level_script_wait_file;

LevelScriptWait::LevelScriptWait(Allocator& allocator) noexcept
    : allocator_(allocator), file_(allocator) {
}

LevelScriptWait::~LevelScriptWait() noexcept {
    End();
}

Result<void> LevelScriptWait::Start(const LevelEditorMenuContext& context,
                                    UniquePtr<LevelScriptWaitTask> task, StringView file) noexcept {
    End();
    if (!task || context.levels == nullptr || context.sparks == nullptr ||
        !context.levels->IsOpen()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> ready = file_.TryAssign(file);
    if (ready) {
        auto added = context.sparks->OnProgramChanged().TryAddRaw(
            this, &LevelScriptWait::HandleProgramChanged);
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        if (added) {
            changed_ = added.Value();
        }
    }

    if (!ready) {
        file_.Clear();
        return ready;
    }

    context_ = context;
    task_ = Move(task);
    level_ = context.levels->LevelId();
    compile_ = context.sparks->CompileState();
    waiting_ = true;
    TryTask();
    if (waiting_) {
        ShowNotice();
    }

    return ready;
}

void LevelScriptWait::Update() noexcept {
    if (!waiting_) {
        return;
    }

    if (!IsLevelOpen()) {
        LeaveLevel();
        return;
    }

    if (task_->IsObsolete(*context_.levels)) {
        // 기다리는 동안 사용자가 다른 것을 골랐다. 바꾸지 않는다.
        End();
        return;
    }

    if (const SparksCompileState compile = context_.sparks->CompileState(); compile != compile_) {
        compile_ = compile;
        ShowReason();
    }

    if (away_) {
        // 다시 연 레벨에는 새 프로그램이 적용되어 있다.
        away_ = false;
        change_ = SparksProgramChange::Applied;
        ShowReason();
        TryTask();
    } else if (retry_) {
        TryTask();
    }
}

bool LevelScriptWait::NeedsFrames() const noexcept {
    return waiting_ && retry_ && !IsBusy();
}

void LevelScriptWait::End() noexcept {
    if (!waiting_) {
        return;
    }

    if (const SharedPtr<ui::NotificationItem> notice = notice_.Lock()) {
        // 사라지는 동안 Cancel을 다시 누르지 못하게 단추를 먼저 감춘다.
        notice->SetCompletionState(ui::NotificationCompletionState::None);
        notice->Fadeout();
    }

    Release();
}

void LevelScriptWait::Release() noexcept {
    (void)context_.sparks->OnProgramChanged().Remove(changed_);
    changed_ = {};
    context_ = {};
    level_ = {};
    task_.Reset();
    file_.Clear();
    notice_.Reset();
    problem_ = {};
    change_ = SparksProgramChange::Applied;
    waiting_ = false;
    retry_ = false;
    away_ = false;
}

void LevelScriptWait::LeaveLevel() noexcept {
    if (change_ == SparksProgramChange::Blocked) {
        away_ = true;
    } else {
        End();
    }
}

void LevelScriptWait::HandleProgramChanged(SparksProgramChange change) noexcept {
    if (!waiting_) {
        return;
    }

    if (!IsLevelOpen()) {
        LeaveLevel();
        return;
    }

    change_ = change;
    const bool applied =
        change == SparksProgramChange::Applied || change == SparksProgramChange::Rebuilt;
    if (applied) {
        problem_ = {};
    }

    ShowReason();
    if (applied) {
        TryTask();
    }
}

Text LevelScriptWait::Reason() const noexcept {
    if (!problem_.IsEmpty()) {
        return problem_.Clone();
    }

    switch (compile_) {
    case SparksCompileState::Off:
        return context_.sparks->CompileOffReason();
    case SparksCompileState::Cancelled:
        return Text(CancelledText);
    case SparksCompileState::Failed:
        return Text(CompileFailedText);
    case SparksCompileState::Ready:
        break;
    }

    switch (change_) {
    case SparksProgramChange::CompileFailed:
        return Text(CompileFailedText);
    case SparksProgramChange::Refused:
    case SparksProgramChange::Unavailable:
        return Text(RefusedText);
    case SparksProgramChange::Blocked:
        return Text(BlockedText);
    case SparksProgramChange::Applied:
    case SparksProgramChange::Rebuilt:
        break;
    }

    return Text::FromValue(file_.View());
}

bool LevelScriptWait::IsLevelOpen() const noexcept {
    return context_.levels->IsOpen() && context_.levels->LevelId() == level_ &&
           context_.levels->GetWorld() != nullptr;
}

bool LevelScriptWait::IsBusy() const noexcept {
    // 열린 Transaction에 끼어들면 사용자의 끌기와 한 번에 되돌려진다.
    return (context_.tryout != nullptr && context_.tryout->IsTryoutInProgress()) ||
           (context_.levels->Document() != nullptr &&
            context_.levels->Document()->History().IsOpen());
}

void LevelScriptWait::TryTask() noexcept {
    retry_ = false;
    EditorLevelSession& levels = *context_.levels;
    if (task_->IsObsolete(levels)) {
        End();
        return;
    }

    if (IsBusy()) {
        retry_ = true;
        return;
    }

    Text problem;
    switch (task_->Try(levels, problem)) {
    case LevelScriptWaitResult::Pending:
        problem_ = Move(problem);
        ShowReason();
        break;
    case LevelScriptWaitResult::Busy:
        retry_ = true;
        break;
    case LevelScriptWaitResult::Done:
        FinishNotice(task_->DoneText(), {}, ui::NotificationCompletionState::Success);
        Release();
        break;
    case LevelScriptWaitResult::Failed:
        LogFailure(task_->FailedText(), problem);
        if (notice_.Lock()) {
            FinishNotice(task_->FailedText(), Move(problem), ui::NotificationCompletionState::Fail);
        } else if (context_.notifications != nullptr) {
            // 시작하자마자 실패했다.
            ShowLevelScriptProblem(allocator_, *context_.notifications, task_->FailedText(),
                                   Result<bool>::Success(false), problem);
        }

        Release();
        break;
    case LevelScriptWaitResult::Obsolete:
        End();
        break;
    }
}

void LevelScriptWait::ShowNotice() noexcept {
    if (context_.notifications == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = task_->WaitingText();
    info.subText = Reason();
    info.fireAndForget = false;
    info.defaultState = ui::NotificationCompletionState::Pending;
    auto added = info.buttons.TryPushBack(
        {.text = Text(ui::CommonText::Cancel),
         .onClicked = Delegate<void()>::CreateRaw(this, &LevelScriptWait::End)});
    WarnNotice(added);
    (void)context_.notifications->AddShowMessageLogLink(info, SparksMessageLogId);
    // 띄우지 못하면 Add가 까닭을 로그에 남긴다. 기다리기는 계속한다.
    if (auto shown = context_.notifications->Add(Move(info)); shown) {
        notice_ = shown.Value();
    }
}

void LevelScriptWait::ShowReason() noexcept {
    if (const SharedPtr<ui::NotificationItem> notice = notice_.Lock()) {
        WarnNotice(notice->SetSubText(Reason()));
    }
}

void LevelScriptWait::FinishNotice(Text title, Text reason,
                                   ui::NotificationCompletionState state) noexcept {
    if (const SharedPtr<ui::NotificationItem> notice = notice_.Lock()) {
        WarnNotice(notice->SetText(Move(title)));
        if (state == ui::NotificationCompletionState::Fail) {
            // 외부 편집기를 보는 동안 끝나기 쉽다. 오래 보인다.
            WarnNotice(notice->SetExpireDuration(LevelScriptProblemSeconds));
        }

        WarnNotice(notice->SetSubText(Move(reason)));
        if (notice->HyperlinkElement() != nullptr) {
            WarnNotice(notice->SetHyperlink({}));
        }

        notice->SetCompletionState(state);
        notice->ExpireAndFadeout();
    }
}

} // namespace rocks::editor
