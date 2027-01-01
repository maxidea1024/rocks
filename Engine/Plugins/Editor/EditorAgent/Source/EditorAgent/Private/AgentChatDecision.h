#pragma once

#include "AgentChatRequest.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// 물음이 어떻게 끝났는지다.
enum class AgentChatOutcome : uint8 {
    Allowed, // Question이면 답했다
    AllowedInChat,
    Declined,
    Withdrawn // 답하기 전에 차례가 끝났거나 에이전트가 거뒀다
};

// 끝난 물음의 기록이다. 카드는 사라지지만 무엇을 허락하고 거절했는지는 대화에 남는다.
//
// 도구가 물은 것은 그 도구의 항목에 붙고, 나머지는 Request 항목이 된다.
struct AgentChatDecision {
    explicit AgentChatDecision(Allocator& allocator) noexcept
        : title(allocator), detail(allocator), answer(allocator), note(allocator),
          questions(allocator) {
    }

    // 무엇을 물었는지다. 도구에 붙은 것이면 비었다.
    String title;
    String detail;
    // 고른 답에 에이전트가 지은 이름이다. 비면 outcome으로 짓는다.
    String answer;
    // 거절하며 적은 까닭이다.
    String note;
    // Question의 물음과 답이다. 고를 것들은 비었다.
    Array<AgentChatQuestion> questions;
    AgentChatRequestKind kind = AgentChatRequestKind::Other;
    AgentChatOutcome outcome = AgentChatOutcome::Allowed;
};

} // namespace rocks::editor
