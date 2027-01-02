#pragma once

#include <IkRig/IkBindIssue.h>
#include <IkRig/IkRigIssue.h>
#include <Localization/Text.h>

namespace rocks::editor {

// rig 검사가 찾은 잘못을 사용자에게 보일 글이다(Docs/Design/IkRig 6.6절).
Text IkRigIssueText(IkRigIssue::Kind kind) noexcept;
// 메시에 연결하지 못한 까닭이다. 본이나 목표의 이름은 따로 보인다.
Text IkBindIssueText(IkBindIssue issue) noexcept;
// 잘못의 글 뒤에 무엇의 것인지를 붙인다. 예: "The bone is not in the preview mesh. (hand_l)".
// detail이 비면 problem 그대로다.
Text IkRigProblemText(Text&& problem, Text&& detail) noexcept;

} // namespace rocks::editor
