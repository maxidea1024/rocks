#include "InspectorResetNotice.h"

#include "InspectorNoticeText.h"

#include <EditorFramework/Notifications/EditorNotifications.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral ResetFailedText =
    Loc("Inspector.Reset.Failed", "Could not reset {Name} to its default");
constexpr TextLiteral ResetPartlyText =
    Loc("Inspector.Reset.Partly", "Reset {Name} on {Done} of {Total} objects");
constexpr TextLiteral ResetUnsupportedText =
    Loc("Inspector.Reset.Unsupported", "This property does not support resetting its value.");

// 실패한 까닭 한 줄이다. 같은 오류가 여러 까닭에서 나오므로 확실히 아는 것만 문장으로 적는다.
Text FailureCause(const CommandResult& result) noexcept {
    if (result.status == CommandStatus::Rejected) {
        if (result.issue == CommandIssue::Busy) {
            return Text(NoticeBusyText);
        }

        if (result.issue == CommandIssue::ReadOnly) {
            return Text(NoticeReadOnlyText);
        }
    } else if (result.error == ErrorCode::Unsupported) {
        return Text(ResetUnsupportedText);
    }

    return Text::Format(NoticeErrorText, {{"Error", Text::FromValue(CommandFailureName(result))}});
}

} // namespace

void NotifyFailedReset(Allocator& allocator, EditorNotifications* notifications, const Text& name,
                       const CommandResult& result, usize targetCount) noexcept {
    if (notifications == nullptr ||
        (result.status != CommandStatus::Rejected && result.status != CommandStatus::Failed)) {
        return;
    }

    ui::NotificationInfo info(allocator);
    const usize missed = static_cast<usize>(result.outcome.failed) + result.outcome.partial;
    if (result.outcome.written != 0 && missed < targetCount) {
        info.text =
            Text::Format(ResetPartlyText, {{"Name", name.Clone()},
                                           {"Done", static_cast<int64>(targetCount - missed)},
                                           {"Total", static_cast<int64>(targetCount)}});
    } else {
        info.text = Text::Format(ResetFailedText, {{"Name", name.Clone()}});
    }

    info.subText = FailureCause(result);
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications->AddShowLogLink(info);
    (void)notifications->Add(Move(info));
}

} // namespace rocks::editor
