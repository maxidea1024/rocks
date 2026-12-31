#pragma once

#include <Core/Time/DateTime.h>

namespace rocks::editor {

// 대화가 시간을 재는 시계다. 시험은 정한 시각을 준다.
struct AgentChatClock {
    // 커지기만 하는 ms다. 걸린 시간에만 쓴다.
    uint64 (*milliseconds)() noexcept;
    DateTime (*now)() noexcept;

    static AgentChatClock System() noexcept;
};

} // namespace rocks::editor
