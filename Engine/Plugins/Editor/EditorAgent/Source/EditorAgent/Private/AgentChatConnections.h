#pragma once

#include "AgentChat.h"

#include <Core/Text/StringView.h>

namespace rocks::editor {

// 도구 연결이 어느 대화의 것인지 아는 쪽이다(AgentChatLibrary).
class AgentChatConnections {
public:
    // connection을 token을 가진 프로그램의 대화와 잇는다. 모르는 토큰이거나 이미 이어진 토큰이면
    // 거짓이다.
    virtual bool Connect(uint64 connection, StringView token) noexcept = 0;
    virtual void Disconnect(uint64 connection) noexcept = 0;
    // connection의 대화다. 밖에서 붙은 에이전트면 nullptr이다. 다음 프레임까지 들고 있지 않는다.
    virtual AgentChat* ChatOf(uint64 connection) noexcept = 0;
    // Plan 모드로 일하는 대화다. 없으면 nullptr이다.
    virtual AgentChat* PlanningChat() noexcept = 0;

protected:
    ~AgentChatConnections() = default;
};

} // namespace rocks::editor
