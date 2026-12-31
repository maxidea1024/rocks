#pragma once

#include "AgentChatClaudeModel.h"
#include "AgentChatRequest.h"
#include "AgentChatSignal.h"
#include "AgentChatTool.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>

// Claude Code의 stream-json 값을 대화의 자료로 바꾼다. 실패는 모두 할당 오류다.
namespace rocks::editor {

struct AgentChatClaudeAnswer {
    static constexpr StringView Allow = "allow";
    static constexpr StringView AllowInChat = "always";
    static constexpr StringView Deny = "deny";
};

Result<void> AgentChatReadClaudeModels(JsonValue list,
                                       Array<AgentChatClaudeModel>& models) noexcept;
// 답의 조각 하나다(stream_event).
Result<void> AgentChatReadClaudeEvent(JsonValue event, AgentChatSignalWriter& signals) noexcept;
// 다 쓴 말 하나다(assistant).
Result<void> AgentChatReadClaudeMessage(JsonValue message, AgentChatSignalWriter& signals) noexcept;
// 하위 에이전트가 한 말이다. 그것이 부른 도구들을 parent의 activity로 알린다.
Result<void> AgentChatReadClaudeSubagent(StringView parent, JsonValue message,
                                         AgentChatSignalWriter& signals) noexcept;
// 도구의 결과다(user).
Result<void> AgentChatReadClaudeResults(JsonValue root, AgentChatSignalWriter& signals) noexcept;
// can_use_tool의 request다. rules가 참이면 "이 대화 동안 허용"도 고를 수 있다.
Result<void> AgentChatReadClaudeAsk(JsonValue asked, bool rules,
                                    AgentChatRequest& request) noexcept;

} // namespace rocks::editor
