#include "LevelScriptWait.h"

#include "../LevelEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <EditorFramework/Shell/SparksProject.h>
#include <Localization/Loc.h>
#include <Object/ClassRef.h>
#include <UiFramework/Notifications/NotificationInfo.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Text/CommonText.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>
#include <World/World.h>

namespace rocks::editor {

namespace level_script_wait_file {

namespace {

constexpr TextLiteral WaitingText =
    Loc("LevelEditor.LevelScript.Waiting", "Waiting for the level script to compile");
constexpr TextLiteral AddedText =
    Loc("LevelEditor.LevelScript.Added", "The level script was added to the level");
constexpr TextLiteral CompileFailedText =
    Loc("LevelEditor.LevelScript.CompileFailed",
        "The Sparks scripts do not compile. Fix the errors and save.");
constexpr TextLiteral RefusedText =
    Loc("LevelEditor.LevelScript.Refused",
        "The compiled scripts could not be applied. The Output Log has the reason.");
constexpr TextLiteral BlockedText =
    Loc("LevelEditor.LevelScript.Blocked", "Reopen the level to apply the compiled scripts.");
constexpr TextLiteral NotLevelScriptText =
    Loc("LevelEditor.LevelScript.NotLevelScript",
        "The class {Class} does not derive from LevelScript.");
constexpr TextLiteral CannotAssignText =
    Loc("LevelEditor.LevelScript.CannotAssign",
        "The class {Class} could not be added to the level ({Error}).");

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
    : allocator_(allocator), toolName_(allocator), file_(allocator) {
}

LevelScriptWait::~LevelScriptWait() noexcept {
    End();
}

Result<void> LevelScriptWait::Start(const LevelEditorMenuContext& context, StringView toolName,
                                    StringView file) noexcept {
    End();
    if (context.levels == nullptr || context.types == nullptr || context.sparks == nullptr ||
        !context.levels->IsOpen()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Result<void> ready = toolName_.TryAssign(toolName);
    if (ready) {
        ready = file_.TryAssign(file);
    }

    if (ready) {
        auto added = context.sparks->OnProgramChanged().TryAddRaw(
            this, &LevelScriptWait::HandleProgramChanged);
        ready = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        if (added) {
            changed_ = added.Value();
        }
    }

    if (!ready) {
        toolName_.Clear();
        file_.Clear();
        return ready;
    }

    context_ = context;
    level_ = context.levels->LevelId();
    waiting_ = true;
    TryAssign();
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
        End();
        return;
    }

    if (retry_) {
        TryAssign();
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
    toolName_.Clear();
    file_.Clear();
    notice_.Reset();
    waiting_ = false;
    retry_ = false;
}

void LevelScriptWait::HandleProgramChanged(SparksProgramChange change) noexcept {
    if (!waiting_) {
        return;
    }

    if (!IsLevelOpen()) {
        End();
        return;
    }

    switch (change) {
    case SparksProgramChange::Applied:
    case SparksProgramChange::Rebuilt:
        ShowReason({});
        TryAssign();
        break;
    case SparksProgramChange::CompileFailed:
        ShowReason(Text(CompileFailedText));
        break;
    case SparksProgramChange::Refused:
    case SparksProgramChange::Unavailable:
        ShowReason(Text(RefusedText));
        break;
    case SparksProgramChange::Blocked:
        ShowReason(Text(BlockedText));
        break;
    }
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

void LevelScriptWait::TryAssign() noexcept {
    retry_ = false;
    if (IsBusy()) {
        retry_ = true;
        return;
    }

    ClassReferenceTextFailure failure{};
    auto type = ParseClassReferenceText(*context_.types, toolName_.View(),
                                        ObjectTypeIdOf<LevelScript>(), &failure);
    if (!type) {
        if (failure == ClassReferenceTextFailure::NotDerived ||
            failure == ClassReferenceTextFailure::NotAClass) {
            ShowReason(
                Text::Format(NotLevelScriptText, {{"Class", Text::FromValue(toolName_.View())}}));
        } else if (type.Error() != ErrorCode::NotFound) {
            ShowReason(Text::Format(CannotAssignText,
                                    {{"Class", Text::FromValue(toolName_.View())},
                                     {"Error", Text::FromValue(ErrorCodeName(type.Error()))}}));
        }

        return;
    }

    EditorLevelSession& levels = *context_.levels;
    const ObjectHandle level = levels.Level();
    if (!levels.GetWorld()->GetLevelScript(level).IsNull()) {
        // 기다리는 동안 다른 것이 지정됐다. 사용자가 고른 것을 바꾸지 않는다.
        End();
        return;
    }

    const ClassRef<LevelScript> script(type.Value());
    CommandHeader header;
    header.document = levels.Document()->Id();
    const CommandResult made =
        levels.StructureCommands().SetLevelScript(header, level, script, true);
    if (made.IsSuccess() || !made.created.IsNull()) {
        FinishNotice();
        Release();
        return;
    }

    if (made.issue == CommandIssue::Busy) {
        retry_ = true;
        return;
    }

    ShowReason(
        Text::Format(CannotAssignText, {{"Class", Text::FromValue(toolName_.View())},
                                        {"Error", Text::FromValue(ErrorCodeName(made.error))}}));
}

void LevelScriptWait::ShowNotice() noexcept {
    if (context_.notifications == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator_);
    info.text = Text(WaitingText);
    info.subText = Text::FromValue(file_.View());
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

void LevelScriptWait::ShowReason(const Text& reason) noexcept {
    if (const SharedPtr<ui::NotificationItem> notice = notice_.Lock()) {
        WarnNotice(
            notice->SetSubText(reason.IsEmpty() ? Text::FromValue(file_.View()) : reason.Clone()));
    }
}

void LevelScriptWait::FinishNotice() noexcept {
    if (const SharedPtr<ui::NotificationItem> notice = notice_.Lock()) {
        WarnNotice(notice->SetText(Text(AddedText)));
        WarnNotice(notice->SetSubText({}));
        if (notice->HyperlinkElement() != nullptr) {
            WarnNotice(notice->SetHyperlink({}));
        }

        notice->SetCompletionState(ui::NotificationCompletionState::Success);
        notice->ExpireAndFadeout();
    }
}

} // namespace rocks::editor
