#pragma once

#include "AgentChatOption.h"
#include "AgentChatPlanStep.h"
#include "AgentChatRequest.h"
#include "AgentChatTool.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>

// Agent Client Protocol의 값을 대화의 자료로 바꾼다. 실패는 모두 할당 오류다.
namespace rocks::editor {

// tool_call, tool_call_update, 허락의 toolCall은 모양이 같다.
Result<void> AgentChatReadAcpTool(JsonValue call, AgentChatTool& tool) noexcept;
// 지금 있는 것을 버리고 configOptions로 채운다.
Result<void> AgentChatReadAcpOptions(JsonValue list, Array<AgentChatOption>& options) noexcept;
// configOptions를 모르는 에이전트의 modes와 models다.
Result<void> AgentChatReadAcpModes(JsonValue session, Array<AgentChatOption>& options) noexcept;
Result<void> AgentChatReadAcpPlan(JsonValue entries, Array<AgentChatPlanStep>& steps) noexcept;
Result<void> AgentChatReadAcpAnswers(JsonValue options, Array<AgentChatAnswer>& answers) noexcept;

} // namespace rocks::editor
