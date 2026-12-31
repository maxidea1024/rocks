#include "AgentChatScriptLink.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace {

// 부른 쪽이 준 줄들을 하나씩 준다.
template <typename Visit>
Result<void> ForEachLine(StringView lines, Visit&& visit) noexcept {
    while (!lines.IsEmpty()) {
        const usize found = lines.Find("\n");
        const usize end = found == IndexNone ? lines.ByteCount() : found;
        const StringView line = lines.SliceBytes(0, end);
        const usize next = found == IndexNone ? end : end + 1;
        lines = lines.SliceBytes(next, lines.ByteCount() - next);
        if (line.IsEmpty()) {
            continue;
        }

        if (Result<void> done = visit(line); !done) {
            return done;
        }
    }

    return Result<void>::Success();
}

StringView RequestIdOf(StringView line) noexcept {
    constexpr StringView Name = "\"request_id\":\"";
    const usize at = line.Find(Name);
    if (at == IndexNone) {
        return {};
    }

    const usize begin = at + Name.ByteCount();
    const StringView rest = line.SliceBytes(begin, line.ByteCount() - begin);
    const usize end = rest.Find("\"");
    return end == IndexNone ? StringView() : rest.SliceBytes(0, end);
}

} // namespace

AgentChatScriptLink::AgentChatScriptLink(Allocator& allocator,
                                         const AgentChatScript& script) noexcept
    : allocator_(allocator), script_(script), events_(allocator) {
}

Result<void> AgentChatScriptLink::Start(const AgentChatCommand&) noexcept {
    if (running_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    running_ = true;
    return Result<void>::Success();
}

Result<void> AgentChatScriptLink::Send(StringView lines) noexcept {
    if (!running_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return ForEachLine(lines, [this](StringView line) noexcept { return Answer(line); });
}

void AgentChatScriptLink::Stop() noexcept {
    running_ = false;
    events_.Clear();
}

bool AgentChatScriptLink::IsRunning() const noexcept {
    return running_;
}

bool AgentChatScriptLink::HasEvents() const noexcept {
    return !events_.IsEmpty();
}

void AgentChatScriptLink::Take(Array<AgentChatLinkEvent>& events) noexcept {
    events = Move(events_);
    events_ = Array<AgentChatLinkEvent>(allocator_);
}

Result<void> AgentChatScriptLink::Answer(StringView line) noexcept {
    // 사용자의 말과 허락이 대본을 넘긴다. 나머지는 프로그램의 살림이다.
    if (!line.Contains("\"control_request\"")) {
        return SayNext();
    }

    const StringView request = RequestIdOf(line);
    if (line.Contains("\"subtype\":\"initialize\"")) {
        return Reply(request, R"({"models":[{"value":"default","displayName":"Default",)"
                              R"("resolvedModel":"default-1",)"
                              R"("supportedEffortLevels":["low","high"]}]})");
    }

    if (line.Contains("\"subtype\":\"get_settings\"")) {
        return Reply(request, R"({"applied":{"model":"default-1","effort":"high"}})");
    }

    if (line.Contains("\"subtype\":\"generate_session_title\"")) {
        StringBuilder<256> title(allocator_);
        title.Append(R"({"title":")").Append(script_.title).Append("\"}");
        return title.HasFailed() ? Result<void>::Failure(ErrorCode::OutOfMemory)
                                 : Reply(request, title.View());
    }

    return Reply(request, "{}");
}

Result<void> AgentChatScriptLink::SayNext() noexcept {
    if (next_ >= script_.answers.Size()) {
        return Result<void>::Success();
    }

    return ForEachLine(script_.answers[next_++],
                       [this](StringView line) noexcept { return Say(line); });
}

Result<void> AgentChatScriptLink::Reply(StringView request, StringView response) noexcept {
    StringBuilder<512> line(allocator_);
    line.Append(R"({"type":"control_response","response":{"subtype":"success","request_id":")")
        .Append(request)
        .Append(R"(","response":)")
        .Append(response)
        .Append("}}");
    return line.HasFailed() ? Result<void>::Failure(ErrorCode::OutOfMemory) : Say(line.View());
}

Result<void> AgentChatScriptLink::Say(StringView line) noexcept {
    AgentChatLinkEvent event(allocator_);
    if (auto kept = event.text.TryAssign(line); !kept) {
        return kept;
    }

    return events_.TryPushBack(Move(event));
}

} // namespace rocks::editor
