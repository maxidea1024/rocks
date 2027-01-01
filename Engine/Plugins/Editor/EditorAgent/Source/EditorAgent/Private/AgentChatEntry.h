#pragma once

#include "AgentChatAttachment.h"
#include "AgentChatDecision.h"
#include "AgentChatPlanStep.h"
#include "AgentChatSignal.h"
#include "AgentChatTool.h"
#include "AgentLevelChange.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Core/Time/DateTime.h>

namespace rocks::editor {

enum class AgentChatEntryKind : uint8 {
    User,
    Answer,
    Thought,
    Tool,
    Plan,
    Changes, // 차례가 레벨과 파일에 한 일이다. 차례의 끝에 온다
    Notice,  // 문제를 알린다. fault가 있다
    Request  // 도구 줄이 없는 물음이 끝났다. decision이 있다
};

// 접은 것과 펼친 것이다. Auto는 화면이 정한다(일하는 동안 펼친다).
enum class AgentChatFold : uint8 {
    Auto,
    Open,
    Closed
};

// 대화에 보이는 한 덩어리다.
struct AgentChatEntry {
    explicit AgentChatEntry(Allocator& allocator) noexcept
        : text(allocator), attachments(allocator), steps(allocator), edits(allocator),
          files(allocator) {
    }

    // 대화 안에서 커지기만 하는 번호다. 다시 쓰지 않는다.
    uint64 number = 0;
    // 든 차례의 번호다.
    uint64 turn = 0;
    // 보이는 것이 바뀔 때마다 커진다.
    uint32 revision = 0;
    AgentChatEntryKind kind = AgentChatEntryKind::User;
    // Notice에서만 쓴다.
    AgentChatFault fault = AgentChatFault::None;
    AgentChatFold fold = AgentChatFold::Auto;
    // Tool에서, 이것으로 시작하는 카드의 접기다.
    AgentChatFold cardFold = AgentChatFold::Auto;
    String text;
    Array<AgentChatAttachment> attachments; // User와 Tool(에이전트가 본 그림)
    Array<AgentChatPlanStep> steps;         // Plan
    UniquePtr<AgentChatTool> tool;          // Tool
    UniquePtr<AgentChatDecision> decision;  // Request와 허락을 물은 Tool
    Array<AgentLevelEditRecord> edits;      // Changes
    Array<AgentChatFileChange> files;       // Changes
    // Changes를 되돌렸다.
    bool reverted = false;
    // Thought가 시작하고 끝난 때다(ms).
    uint64 started = 0;
    uint64 ended = 0;
    // 기록했는지다.
    bool recorded = false;
    DateTime when{};
};

} // namespace rocks::editor
