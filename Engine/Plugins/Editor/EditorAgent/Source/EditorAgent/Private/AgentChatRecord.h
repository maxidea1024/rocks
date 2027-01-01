#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Time/DateTime.h>

namespace rocks::editor {

// 사용자가 고른 선택 하나다.
struct AgentChatPick {
    explicit AgentChatPick(Allocator& allocator) noexcept : option(allocator), value(allocator) {
    }

    String option;
    String value;
};

// 대화 목록에 필요한 것이다. 대화의 내용은 열 때 읽는다.
struct AgentChatRecord {
    explicit AgentChatRecord(Allocator& allocator) noexcept
        : id(allocator), agent(allocator), command(allocator), title(allocator),
          session(allocator), picks(allocator) {
    }

    // 폴더의 이름이다(IsAgentChatId).
    String id;
    // 답하는 에이전트의 이름과 명령줄이다. 명령줄이 비면 Claude Code다.
    String agent;
    String command;
    String title;
    // 에이전트가 기억하는 대화의 ID다. 비면 이어 갈 수 없다.
    String session;
    Array<AgentChatPick> picks;
    DateTime created{};
    // 마지막으로 말한 때다. 목록의 순서다.
    DateTime used{};
    bool titleByUser = false;
    bool pinned = false;
};

} // namespace rocks::editor
