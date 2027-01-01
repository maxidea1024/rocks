#pragma once

#include "AgentChat.h"

#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// turn의 답을 이룬 글을 빈 줄로 이어 쓴다. 생각과 도구는 넣지 않는다.
void WriteAgentChatAnswer(const AgentChat& chat, uint64 turn, StringBuilderBase& out) noexcept;

// 대화 전체를 마크다운으로 쓴다. 도구는 한 일만 한 줄씩, 바뀐 것은 수와 파일 이름을 쓴다. 생각은
// 넣지 않는다. agent는 답한 에이전트의 이름이다.
void WriteAgentChatMarkdown(const AgentChat& chat, StringView agent,
                            StringBuilderBase& out) noexcept;

} // namespace rocks::editor
