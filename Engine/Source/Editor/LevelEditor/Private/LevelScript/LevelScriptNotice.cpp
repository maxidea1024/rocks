#include "LevelScriptNotice.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Localization/Loc.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace level_script_notice_file {

namespace {

// 까닭을 읽을 시간(초)이다.
constexpr float ProblemNoticeSeconds = 8.0f;

constexpr TextLiteral ErrorText =
    Loc("LevelEditor.LevelScript.Error", "An error occurred ({Error}).");

} // namespace

} // namespace level_script_notice_file

using namespace level_script_notice_file;

void ShowLevelScriptProblem(Allocator& allocator, EditorNotifications& notifications, Text title,
                            const Result<bool>& result, const Text& problem) noexcept {
    if (result && result.Value()) {
        return;
    }

    ui::NotificationInfo info(allocator);
    info.text = Move(title);
    info.subText =
        result
            ? problem.Clone()
            : Text::Format(ErrorText, {{"Error", Text::FromValue(ErrorCodeName(result.Error()))}});
    info.defaultState = ui::NotificationCompletionState::Fail;
    info.expireDuration = ProblemNoticeSeconds;
    (void)notifications.Add(Move(info));
}

} // namespace rocks::editor
