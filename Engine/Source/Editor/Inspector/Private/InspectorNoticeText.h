#pragma once

#include <EditorBackend/Commands/CommandTypes.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>

namespace rocks::editor {

// 인스펙터의 실패 알림(버튼 누르기·되돌리기)이 함께 쓰는 까닭 문구다.
inline constexpr TextLiteral NoticeBusyText =
    Loc("Inspector.Buttons.Busy", "Another edit is still in progress.");
inline constexpr TextLiteral NoticeReadOnlyText =
    Loc("Inspector.Buttons.ReadOnly", "The document is read-only.");
inline constexpr TextLiteral NoticeErrorText = Loc("Inspector.Buttons.Error", "Error: {Error}.");

// 명령이 거부되거나 실패한 까닭의 이름이다. 거부는 오류 코드 없이 이유만 있을 수 있다.
inline StringView CommandFailureName(const CommandResult& command) noexcept {
    return command.status == CommandStatus::Rejected ? CommandIssueName(command.issue)
                                                     : ErrorCodeName(command.error);
}

} // namespace rocks::editor
