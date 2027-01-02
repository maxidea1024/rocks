#pragma once

#include "AgentChatLink.h"
#include "AgentChatScript.h"

namespace rocks::editor {

// 프로그램을 띄우지 않고 대본대로 답하는 길이다. self-test만 쓴다.
//
// 게임 스레드 전용이다. script와 그 글은 이 객체보다 오래 산다.
class AgentChatScriptLink final : public AgentChatLink {
public:
    AgentChatScriptLink(Allocator& allocator, const AgentChatScript& script) noexcept;

    Result<void> Start(const AgentChatCommand& command) noexcept override;
    Result<void> Send(StringView lines) noexcept override;
    void Stop() noexcept override;
    bool IsRunning() const noexcept override;
    bool HasEvents() const noexcept override;
    void Take(Array<AgentChatLinkEvent>& events) noexcept override;

private:
    Result<void> Answer(StringView line) noexcept;
    // 대본의 다음 답을 말한다.
    Result<void> SayNext() noexcept;
    Result<void> Reply(StringView request, StringView response) noexcept;
    Result<void> Say(StringView line) noexcept;

    Allocator& allocator_;
    const AgentChatScript& script_;
    Array<AgentChatLinkEvent> events_;
    usize next_ = 0;
    bool running_ = false;
};

} // namespace rocks::editor
