#pragma once

#include "AgentChatAttachment.h"

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 에이전트에게 보낼 말 하나다.
struct AgentChatSay {
    // 사용자의 글과 따로 보내는 문맥이다. 비면 보내지 않는다.
    StringView context{};
    StringView text{};
    // 그림만 보낸다. 나머지는 context에 글로 들어 있다.
    Span<const AgentChatAttachment> attachments{};
};

// 그림을 적는 꼴이 규격마다 다르다.
enum class AgentChatImageForm : uint8 {
    Claude,
    Acp
};

// say를 content 블록의 배열로 쓴다. 실패는 할당 오류다.
Result<void> AgentChatWriteSay(const AgentChatSay& say, AgentChatImageForm form, Allocator& scratch,
                               JsonWriter& json) noexcept;

} // namespace rocks::editor
