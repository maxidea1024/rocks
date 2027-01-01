#pragma once

#include "../Private/AgentChatLink.h"

#include <Core/Memory/Allocator.h>
#include <Core/Move.h>

namespace rocks::agent_chat_test {

// 프로그램 없이 대화를 시험하는 길이다. 시험이 프로그램의 줄을 넣고 보낸 것을 본다.
class FakeLink final : public editor::AgentChatLink {
public:
    explicit FakeLink(Allocator& allocator) noexcept
        : sent(allocator), allocator_(allocator), all_(allocator), queue_(allocator) {
    }

    Result<void> Start(const editor::AgentChatCommand&) noexcept override {
        running = true;
        ++starts;
        queue_.Clear();
        return Result<void>::Success();
    }

    Result<void> Send(StringView lines) noexcept override {
        if (!running) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        Result<void> kept = all_.TryAppend(lines);
        return kept ? sent.TryAppend(lines) : Move(kept);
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

    // 지금까지 보낸 것에서 마지막 before 뒤부터 after 앞까지다. 없으면 빈 글이다.
    StringView LastText(StringView before, StringView after) const noexcept {
        return LastIn(all_.View(), before, after);
    }

    // 마지막 mark보다 앞에서 찾는다.
    StringView LastTextBefore(StringView mark, StringView before, StringView after) const noexcept {
        const usize end = FindLast(all_.View(), mark);
        return end == IndexNone ? StringView()
                                : LastIn(all_.View().SliceBytes(0, end), before, after);
    }

    bool running = false;
    uint32 starts = 0;
    String sent;

private:
    static usize FindLast(StringView text, StringView part) noexcept {
        return text.Find(part, StringComparison::CaseSensitive, StringSearchDirection::FromEnd);
    }

    static StringView LastIn(StringView text, StringView before, StringView after) noexcept {
        const usize at = FindLast(text, before);
        if (at == IndexNone) {
            return {};
        }

        const usize begin = at + before.ByteCount();
        const StringView rest = text.SliceBytes(begin, text.ByteCount() - begin);
        const usize end = rest.Find(after);
        return end == IndexNone ? rest : rest.SliceBytes(0, end);
    }

    bool Put(editor::AgentChatLinkEventKind kind, StringView text) noexcept {
        editor::AgentChatLinkEvent event(allocator_);
        event.kind = kind;
        return event.text.TryAssign(text) && queue_.TryPushBack(Move(event));
    }

    Allocator& allocator_;
    String all_;
    Array<editor::AgentChatLinkEvent> queue_;
};

} // namespace rocks::agent_chat_test
