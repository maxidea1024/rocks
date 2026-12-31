#pragma once

#include "AgentChatTool.h"

#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// name이 이 에디터의 도구를 부르면 그 도구의 이름이다. 아니면 비어 있다. 에이전트마다 적는 꼴이
// 다르다: "mcp__rocks__edit", "rocks/edit", "rocks.edit", "edit (rocks MCP Server)".
StringView AgentChatLevelToolOf(StringView name) noexcept;

// 명령을 부르는 도구의 명령줄 전체다. 자르지 않는다. 없으면 빈 글이다.
StringView AgentChatCommandOf(JsonValue input) noexcept;

// 도구의 입력을 읽어 input, subject, count를 채운다. name과 kind를 먼저 채워야 한다.
Result<void> AgentChatReadToolInput(JsonValue input, AgentChatTool& tool) noexcept;

// 도구의 결과에서 글을 모은다. 글 하나이거나 {type:"text", text}의 배열이다.
Result<void> AgentChatReadToolOutput(JsonValue content, AgentChatTool& tool) noexcept;

} // namespace rocks::editor
