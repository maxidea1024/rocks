#include "InspectorButtonNotice.h"

#include "InspectorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/ButtonPressResult.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ButtonFailedText = Loc("Inspector.Buttons.Failed", "{Name} failed");
constexpr TextLiteral ButtonBusyText =
    Loc("Inspector.Buttons.Busy", "Another edit is still in progress.");
constexpr TextLiteral ButtonReadOnlyText =
    Loc("Inspector.Buttons.ReadOnly", "The document is read-only.");
constexpr TextLiteral ButtonPackageText =
    Loc("Inspector.Buttons.Package", "An object the button uses or changes cannot be saved.");
constexpr TextLiteral ButtonStructureText =
    Loc("Inspector.Buttons.Structure",
        "The function tried a change that editor buttons do not support.");
constexpr TextLiteral ButtonStoppedText =
    Loc("Inspector.Buttons.Stopped", "The function stopped with an error.");
constexpr TextLiteral ButtonOpenEditText =
    Loc("Inspector.Buttons.OpenEdit", "The function left an edit open.");
constexpr TextLiteral ButtonErrorText = Loc("Inspector.Buttons.Error", "Error: {Error}.");
constexpr TextLiteral ButtonNotRevertedText =
    Loc("Inspector.Buttons.NotReverted", "{Cause} Some changed values could not be restored.");

// 오류의 이름이다. 거부는 오류 코드 없이 이유만 있을 수 있다.
StringView FailureName(const CommandResult& command) noexcept {
    return command.status == CommandStatus::Rejected ? CommandIssueName(command.issue)
                                                     : ErrorCodeName(command.error);
}

// 실패한 까닭 한 줄이다. 같은 오류라도 실패한 단계마다 뜻이 다르다. 함수가 스스로 돌려준 오류는
// 이름만 보인다.
Text FailureCause(const ButtonPressResult& pressed) noexcept {
    const CommandResult& command = pressed.command;
    switch (pressed.failure) {
    case ButtonPressFailure::Rejected:
        if (command.issue == CommandIssue::Busy) {
            return Text(ButtonBusyText);
        }

        if (command.issue == CommandIssue::ReadOnly) {
            return Text(ButtonReadOnlyText);
        }

        break;
    case ButtonPressFailure::Stopped:
        if (command.error == ErrorCode::Unsupported) {
            return Text(ButtonStructureText);
        }

        if (command.error == ErrorCode::DependencyFailed) {
            return Text(ButtonStoppedText);
        }

        if (command.error == ErrorCode::PermissionDenied) {
            return Text(ButtonPackageText);
        }

        break;
    case ButtonPressFailure::OpenEdit:
        return Text(ButtonOpenEditText);
    case ButtonPressFailure::Record:
        if (command.error == ErrorCode::PermissionDenied) {
            return Text(ButtonPackageText);
        }

        break;
    case ButtonPressFailure::Returned:
    case ButtonPressFailure::None:
        break;
    }

    return Text::Format(ButtonErrorText, {{"Error", Text::FromValue(FailureName(command))}});
}

} // namespace

void NotifyFailedButton(Allocator& allocator, EditorNotifications* notifications, const Text& label,
                        StringView title, const ButtonPressResult& pressed) noexcept {
    Log::Warning(LogInspector,
                 "The editor button {Button} did not finish ({Status}, {Error}, reverted: "
                 "{Reverted})",
                 title, CommandStatusName(pressed.command.status), FailureName(pressed.command),
                 pressed.reverted);
    if (notifications == nullptr) {
        return;
    }

    ui::NotificationInfo info(allocator);
    info.text = Text::Format(ButtonFailedText, {{"Name", label.Clone()}});
    info.subText = FailureCause(pressed);
    if (!pressed.reverted) {
        info.subText = Text::Format(ButtonNotRevertedText, {{"Cause", Move(info.subText)}});
    }

    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications->AddShowLogLink(info);
    (void)notifications->Add(Move(info));
}

} // namespace rocks::editor
