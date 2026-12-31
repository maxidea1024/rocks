#pragma once

#include "AgentChatCommand.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

enum class AgentChatLinkEventKind : uint8 {
    Line, // text는 프로그램이 쓴 한 줄이다
    Ended // 프로그램이 끝났거나 시작하지 못했다. text는 까닭이다(비어 있을 수 있다)
};

struct AgentChatLinkEvent {
    explicit AgentChatLinkEvent(Allocator& allocator) noexcept : text(allocator) {
    }

    AgentChatLinkEventKind kind = AgentChatLinkEventKind::Line;
    String text;
};

// 대화와 에이전트 프로그램 사이의 길이다. 시험은 프로그램 없이 이것을 대신한다.
class AgentChatLink {
public:
    virtual ~AgentChatLink() noexcept = default;

    // 프로그램을 띄운다. 이미 돌고 있으면 WrongContext다. 프로그램을 찾지 못한 것처럼 늦게 아는
    // 실패는 Ended로 온다.
    virtual Result<void> Start(const AgentChatCommand& command) noexcept = 0;
    // '\n'으로 끝나는 줄들을 보낸다. 돌고 있지 않으면 NotReady다.
    virtual Result<void> Send(StringView lines) noexcept = 0;
    // 프로그램을 끝낸다. 꺼내지 않은 사건은 버리고, 그 프로그램의 사건은 더 오지 않는다.
    virtual void Stop() noexcept = 0;
    // Start 뒤 Stop이나 Ended 전인지다.
    virtual bool IsRunning() const noexcept = 0;
    virtual bool HasEvents() const noexcept = 0;
    // 온 사건을 모두 차례대로 꺼낸다. events의 앞 내용은 지운다.
    virtual void Take(Array<AgentChatLinkEvent>& events) noexcept = 0;
};

} // namespace rocks::editor
