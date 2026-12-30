#include "AgentChat.h"

#include "EditorAgentLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

AgentChat::AgentChat(Allocator& allocator, AgentChatLink& link, Prepare&& prepare) noexcept
    : allocator_(allocator), link_(link), prepare_(Move(prepare)), claude_(allocator),
      acp_(allocator), dialect_(&claude_), entries_(allocator), requests_(allocator),
      events_(allocator), signals_(allocator), session_(allocator) {
}

AgentChat::~AgentChat() noexcept {
    link_.Stop();
}

bool AgentChat::Post(const StringBuilderBase& lines, const Result<void>& written) noexcept {
    Result<void> sent = written ? lines.Status() : Result<void>::Failure(written.Error());
    if (sent && !lines.View().IsEmpty()) {
        sent = link_.Send(lines.View());
    }

    if (!sent) {
        Log::Error(LogEditorAgent, "The message to the agent could not be sent ({Error})",
                   ErrorCodeName(sent.Error()));
    }

    return static_cast<bool>(sent);
}

bool AgentChat::Send(StringView text) noexcept {
    const StringView said = text.TrimAscii();
    if (waiting_ || said.IsEmpty()) {
        return false;
    }

    ++revision_;
    if (!link_.IsRunning() && !StartProgram()) {
        return false;
    }

    StringBuilder<1024> lines(allocator_);
    const auto written = dialect_->Say(said, lines);
    if (!Post(lines, written)) {
        return false;
    }

    waiting_ = true;
    openAnswer_ = 0;
    static_cast<void>(Add(AgentChatEntryKind::User, said));
    return true;
}

bool AgentChat::StartProgram() noexcept {
    AgentChatCommand command(allocator_);
    problem_ = prepare_.Execute(session_.View(), command);
    if (problem_ != AgentChatProblem::None) {
        return false;
    }

    started_ = false;
    dialect_ = &claude_;
    if (command.acp) {
        dialect_ = &acp_;
    }

    if (auto started = link_.Start(command); !started) {
        Log::Error(LogEditorAgent, "The agent program could not be started ({Error})",
                   ErrorCodeName(started.Error()));
        problem_ = AgentChatProblem::Failed;
        return false;
    }

    StringBuilder<1024> lines(allocator_);
    const auto written = dialect_->Open(command, lines);
    if (!Post(lines, written)) {
        link_.Stop();
        problem_ = AgentChatProblem::Failed;
        return false;
    }

    return true;
}

void AgentChat::Stop() noexcept {
    if (!waiting_) {
        return;
    }

    if (!stopping_) {
        StringBuilder<512> lines(allocator_);
        if (dialect_->Cancel(lines) && Post(lines, Result<void>::Success())) {
            stopping_ = true;
            requests_.Clear();
            ++revision_;
            return;
        }
    }

    EndNow();
}

void AgentChat::EndNow() noexcept {
    link_.Stop();
    EndTurn();
}

void AgentChat::Clear() noexcept {
    EndNow();
    entries_.Clear();
    session_.Clear();
    tokens_ = {};
    problem_ = AgentChatProblem::None;
}

void AgentChat::Answer(usize option) noexcept {
    if (requests_.IsEmpty()) {
        return;
    }

    ++revision_;
    StringBuilder<512> lines(allocator_);
    const auto written = dialect_->Answer(option, lines);
    static_cast<void>(Post(lines, written));
    // 앞에서 지우기는 할당하지 않고 범위도 맞으므로 실패하지 않는다.
    static_cast<void>(requests_.TryRemoveAt(0));
}

void AgentChat::EndTurn() noexcept {
    waiting_ = false;
    stopping_ = false;
    retrying_ = false;
    openAnswer_ = 0;
    requests_.Clear();
    ++revision_;
}

void AgentChat::Update() noexcept {
    if (!link_.HasEvents()) {
        return;
    }

    link_.Take(events_);
    for (const AgentChatLinkEvent& event : events_) {
        if (event.kind == AgentChatLinkEventKind::Ended) {
            EndProgram(event.text.View());
        } else if (!ReadLine(event.text.View())) {
            break;
        }
    }

    events_.Clear();
}

bool AgentChat::ReadLine(StringView line) noexcept {
    signals_.Clear();
    StringBuilder<1024> lines(allocator_);
    if (auto read = dialect_->Read(line, signals_, lines); !read) {
        Log::Warning(LogEditorAgent, "A message from the agent could not be read ({Error})",
                     ErrorCodeName(read.Error()));
    }

    // 끝난 프로그램의 마지막 줄들에는 답할 수 없다.
    if (link_.IsRunning()) {
        static_cast<void>(Post(lines, Result<void>::Success()));
    }

    for (AgentChatSignal& signal : signals_) {
        const bool stopped = signal.kind == AgentChatSignalKind::Finished && signal.restart;
        Apply(signal);
        if (stopped) {
            return false;
        }
    }

    return true;
}

void AgentChat::Apply(AgentChatSignal& signal) noexcept {
    const StringView text = signal.text.View();
    retrying_ = signal.kind == AgentChatSignalKind::Retry;
    ++revision_;
    switch (signal.kind) {
    case AgentChatSignalKind::Started:
        started_ = true;
        if (!session_.TryAssign(text)) {
            session_.Clear();
        }

        break;
    case AgentChatSignalKind::Fragment:
        if (AgentChatEntry* answer = OpenAnswer(); answer != nullptr) {
            // 조각이 빠져도 다 쓴 답이 와서 대신한다.
            static_cast<void>(answer->text.TryAppend(text));
            ++answer->revision;
        } else if (AgentChatEntry* added = Add(AgentChatEntryKind::Agent, text); added != nullptr) {
            openAnswer_ = added->number;
        }

        break;
    case AgentChatSignalKind::Message:
        if (AgentChatEntry* answer = OpenAnswer(); answer != nullptr) {
            static_cast<void>(answer->text.TryAssign(text));
            ++answer->revision;
        } else if (!text.TrimAscii().IsEmpty()) {
            static_cast<void>(Add(AgentChatEntryKind::Agent, text));
        }

        openAnswer_ = 0;
        break;
    case AgentChatSignalKind::Tool:
        openAnswer_ = 0;
        static_cast<void>(Add(AgentChatEntryKind::Tool, text));
        break;
    case AgentChatSignalKind::Retry:
        break;
    case AgentChatSignalKind::Permission: {
        AgentChatRequest request(allocator_);
        request.number = ++lastNumber_;
        request.title = Move(signal.text);
        request.options = Move(signal.options);
        if (auto kept = requests_.TryPushBack(Move(request)); !kept) {
            Log::Error(LogEditorAgent, "A question from the agent could not be kept ({Error})",
                       ErrorCodeName(kept.Error()));
        }

        break;
    }
    case AgentChatSignalKind::Problem:
        openAnswer_ = 0;
        static_cast<void>(Add(AgentChatEntryKind::Error, text, signal.fault));
        break;
    case AgentChatSignalKind::Finished:
        Finish(signal);
        break;
    }
}

void AgentChat::Finish(const AgentChatSignal& signal) noexcept {
    if (signal.fault != AgentChatFault::None) {
        Log::Warning(LogEditorAgent, "The agent stopped: {Reason}", signal.text.View());
        static_cast<void>(Add(AgentChatEntryKind::Error, signal.text.View(), signal.fault));
    }

    if (signal.restart) {
        link_.Stop();
        if (!started_) {
            session_.Clear();
        }

        started_ = false;
    }

    tokens_ = {signal.tokensRead, signal.tokensCached, signal.tokensWritten};
    EndTurn();
}

void AgentChat::EndProgram(StringView reason) noexcept {
    const bool started = started_;
    started_ = false;
    if (!started) {
        // 이어 갈 대화를 찾지 못했을 수 있다. 다음 말은 새 대화로 시작한다.
        session_.Clear();
    }

    if (!waiting_) {
        return;
    }

    // 그만하라는 말에 프로그램을 끝내는 에이전트도 있다.
    if (!stopping_) {
        Log::Warning(LogEditorAgent, "The agent program ended before it answered: {Reason}",
                     reason);
        static_cast<void>(Add(AgentChatEntryKind::Error, reason,
                              started ? AgentChatFault::Ended : AgentChatFault::NotStarted));
    }

    EndTurn();
}

AgentChatEntry* AgentChat::Add(AgentChatEntryKind kind, StringView text,
                               AgentChatFault fault) noexcept {
    if (entries_.Size() >= MaxEntries) {
        // 앞에서 지우기는 할당하지 않고 범위도 맞으므로 실패하지 않는다.
        static_cast<void>(entries_.TryRemoveAt(0));
    }

    AgentChatEntry entry(allocator_);
    entry.kind = kind;
    entry.fault = fault;
    entry.number = ++lastNumber_;
    auto copied = entry.text.TryAssign(text);
    auto added = copied ? entries_.TryEmplaceBack(Move(entry))
                        : Result<AgentChatEntry*>::Failure(copied.Error());
    if (!added) {
        Log::Error(LogEditorAgent, "A chat message could not be kept ({Error})",
                   ErrorCodeName(added.Error()));
        return nullptr;
    }

    return added.Value();
}

AgentChatEntry* AgentChat::OpenAnswer() noexcept {
    // 쓰는 중인 답은 늘 마지막이다.
    const usize count = entries_.Size();
    return openAnswer_ != 0 && count != 0 && entries_[count - 1].number == openAnswer_
               ? &entries_[count - 1]
               : nullptr;
}

} // namespace rocks::editor
