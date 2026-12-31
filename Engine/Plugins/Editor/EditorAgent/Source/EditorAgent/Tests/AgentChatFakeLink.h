#pragma once

#include "../Private/AgentChatLink.h"

#include <Core/Memory/Allocator.h>
#include <Core/Move.h>

namespace rocks::agent_chat_test {

// 프로그램 없이 대화를 시험하는 길이다. 시험이 프로그램의 줄을 넣고 보낸 것을 본다.
class FakeLink final : public editor::AgentChatLink {
public:
    explicit FakeLink(Allocator& allocator) noexcept
        : sent(allocator), allocator_(allocator), queue_(allocator) {
    }

    Result<void> Start(const editor::AgentChatCommand&) noexcept override {
        running = true;
        ++starts;
        queue_.Clear();
        return Result<void>::Success();
    }

    Result<void> Send(StringView lines) noexcept override {
        return running ? sent.TryAppend(lines) : Result<void>::Failure(ErrorCode::NotReady);
    }

    void Stop() noexcept override {
        running = false;
        queue_.Clear();
    }

    bool IsRunning() const noexcept override {
        return running;
    }

    bool HasEvents() const noexcept override {
        return !queue_.IsEmpty();
    }

    void Take(Array<editor::AgentChatLinkEvent>& events) noexcept override {
        events = Move(queue_);
        queue_ = Array<editor::AgentChatLinkEvent>(allocator_);
    }

    bool Say(StringView line) noexcept {
        return Put(editor::AgentChatLinkEventKind::Line, line);
    }

    bool End(StringView reason) noexcept {
        running = false;
        return Put(editor::AgentChatLinkEventKind::Ended, reason);
    }

    // 앞서 본 뒤로 보낸 것에 text가 있는지다. 본 것은 비운다.
    bool TookSent(StringView text) noexcept {
        const bool found = sent.View().Contains(text);
        sent.Clear();
        return found;
    }

    bool running = false;
    uint32 starts = 0;
    String sent;

private:
    bool Put(editor::AgentChatLinkEventKind kind, StringView text) noexcept {
        editor::AgentChatLinkEvent event(allocator_);
        event.kind = kind;
        return event.text.TryAssign(text) && queue_.TryPushBack(Move(event));
    }

    Allocator& allocator_;
    Array<editor::AgentChatLinkEvent> queue_;
};

} // namespace rocks::agent_chat_test
