#pragma once

#include <Core/Time/DateTime.h>

namespace rocks::editor {

enum class AgentChatTurnState : uint8 {
    Running,
    Stopping, // 멈추라고 말하고 기다린다
    Completed,
    Stopped,
    Failed,
    Interrupted // 에디터가 닫혀 끝을 보지 못했다
};

struct AgentChatTokens {
    // 읽은 것에는 캐시에서 읽은 것이 들어 있다.
    uint64 read = 0;
    uint64 cached = 0;
    uint64 written = 0;
};

// 사용자의 말 하나와 그 답이다. 에이전트가 스스로 시작한 차례에는 사용자의 말이 없다.
struct AgentChatTurn {
    uint64 number = 0;
    AgentChatTurnState state = AgentChatTurnState::Running;
    AgentChatTokens tokens{};
    uint64 started = 0; // ms
    uint64 ended = 0;
    DateTime when{};

    bool IsOpen() const noexcept {
        return state == AgentChatTurnState::Running || state == AgentChatTurnState::Stopping;
    }
};

} // namespace rocks::editor
