#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks::editor {

enum class AgentChatPlanStepState : uint8 {
    Pending,
    Active,
    Done
};

// 에이전트가 알린 할 일 목록의 한 줄이다.
struct AgentChatPlanStep {
    explicit AgentChatPlanStep(Allocator& allocator) noexcept : text(allocator) {
    }

    String text;
    AgentChatPlanStepState state = AgentChatPlanStepState::Pending;
};

} // namespace rocks::editor
