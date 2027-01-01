#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// self-test에서 에이전트 프로그램 대신 말하는 대본이다(Docs/Design/EditorAgent 1.14절).
struct AgentChatScript {
    // Claude Code의 stream-json으로 쓴 답이다. 하나가 사용자의 말이나 허락 하나에 답하고, 줄은
    // '\n'으로 나눈다. 다 쓰면 더 답하지 않는다.
    Span<const StringView> answers{};
    // 첫 차례 뒤에 짓는 대화의 제목이다.
    StringView title{};
};

} // namespace rocks::editor
