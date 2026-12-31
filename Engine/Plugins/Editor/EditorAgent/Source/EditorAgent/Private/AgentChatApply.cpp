#include "AgentChat.h"
#include "AgentChatFilePolicy.h"
#include "AgentChatMode.h"
#include "EditorAgentLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

// AgentChat이 에이전트의 신호를 대화에 옮기는 부분이다.
namespace rocks::editor {

namespace {

constexpr usize TitleAboutBytes = 600;

} // namespace

void AgentChat::Apply(AgentChatSignal& signal) noexcept {
    const StringView text = signal.text.View();
    retrying_ = signal.kind == AgentChatSignalKind::Retry;
    ++revision_;
    switch (signal.kind) {
    case AgentChatSignalKind::Ready:
        ready_ = true;
        if (!TellWanted()) {
            TrySay();
        }

        break;
    case AgentChatSignalKind::Started:
        started_ = true;
        if (session_.View() != text) {
            if (!session_.TryAssign(text)) {
                session_.Clear();
            }

            RecordInfo();
        }

        break;
    case AgentChatSignalKind::Busy:
        if (!IsWorking()) {
            // 뒤에서 돌던 일이 끝나 에이전트가 스스로 이어 간다.
            static_cast<void>(AddTurn());
        }

        break;
    case AgentChatSignalKind::Fragment:
    case AgentChatSignalKind::Message:
    case AgentChatSignalKind::ThoughtFragment:
        ApplyText(signal.kind, text);
        break;
    case AgentChatSignalKind::Tool:
        ApplyTool(Move(*signal.tool));
        break;
    case AgentChatSignalKind::Plan:
        ApplyPlan(Move(signal.steps));
        break;
    case AgentChatSignalKind::Options:
        options_ = Move(signal.options);
        AddOwnOptions();
        ++optionsRevision_;
        break;
    case AgentChatSignalKind::OptionSet:
    case AgentChatSignalKind::OptionRefused:
        ApplyChosen(text, signal.kind == AgentChatSignalKind::OptionRefused);
        break;
    case AgentChatSignalKind::Asked:
        ApplyRequest(Move(*signal.request));
        break;
    case AgentChatSignalKind::AskWithdrawn:
        for (usize index = 0; index < requests_.Size(); ++index) {
            if (requests_[index].key.View() == text) {
                RecordDecision(requests_[index], AgentChatOutcome::Withdrawn, {}, {});
                // 범위가 맞으므로 실패하지 않는다.
                static_cast<void>(requests_.TryRemoveAt(index));
                break;
            }
        }

        break;
    case AgentChatSignalKind::Title:
        ApplyTitle(text);
        break;
    case AgentChatSignalKind::Usage:
        contextUsed_ = signal.contextUsed;
        contextSize_ = signal.contextSize;
        break;
    case AgentChatSignalKind::Retry:
        break;
    case AgentChatSignalKind::Problem:
        CloseText();
        static_cast<void>(Add(AgentChatEntryKind::Notice, text, signal.fault));
        break;
    case AgentChatSignalKind::Finished:
        Finish(signal);
        break;
    }
}

void AgentChat::ApplyText(AgentChatSignalKind kind, StringView text) noexcept {
    const AgentChatEntryKind wanted = kind == AgentChatSignalKind::ThoughtFragment
                                          ? AgentChatEntryKind::Thought
                                          : AgentChatEntryKind::Answer;
    AgentChatEntry* open = FindEntry(openText_);
    if (open != nullptr && open->kind != wanted) {
        CloseText();
        open = nullptr;
    }

    const bool whole = kind == AgentChatSignalKind::Message;
    if (open != nullptr) {
        // 조각이 빠져도 다 쓴 답이 와서 대신한다.
        static_cast<void>(whole ? open->text.TryAssign(text) : open->text.TryAppend(text));
        ++open->revision;
    } else if (!text.TrimAscii().IsEmpty() || wanted == AgentChatEntryKind::Thought) {
        const AgentChatEntry* added = Add(wanted, text);
        openText_ = added != nullptr ? added->number : 0;
    }

    if (whole) {
        CloseText();
    }
}

void AgentChat::ApplyTool(AgentChatTool&& tool) noexcept {
    const uint64 now = clock_.milliseconds();
    AgentChatEntry* known = FindTool(tool.id.View());
    if (known == nullptr) {
        if (tool.name.IsEmpty() && tool.title.IsEmpty()) {
            // 도구 줄로 보이지 않는 것(계획, 할 일)의 결과다.
            return;
        }

        CloseText();
        auto made = UniquePtr<AgentChatTool>::TryMake(allocator_, Move(tool));
        known = made ? Add(AgentChatEntryKind::Tool, {}) : nullptr;
        if (known == nullptr) {
            return;
        }

        known->tool = Move(made.Value());
        known->tool->started = now;
    } else {
        // 사용자가 거절한 것을 에이전트는 실패로 알린다.
        const bool declined = known->tool->state == AgentChatToolState::Declined;
        known->tool->Merge(Move(tool));
        known->tool->state = declined && known->tool->state == AgentChatToolState::Failed
                                 ? AgentChatToolState::Declined
                                 : known->tool->state;
        ++known->revision;
    }

    if (!known->tool->IsOpen() && known->tool->ended == 0) {
        known->tool->ended = now;
    }
}

void AgentChat::ApplyPlan(Array<AgentChatPlanStep>&& steps) noexcept {
    // 차례마다 하나를 두고 고쳐 쓴다.
    const uint64 turn = turns_.IsEmpty() ? 0 : turns_.Last().number;
    for (AgentChatEntry& entry : entries_) {
        if (entry.kind == AgentChatEntryKind::Plan && entry.turn == turn) {
            entry.steps = Move(steps);
            ++entry.revision;
            return;
        }
    }

    CloseText();
    if (AgentChatEntry* added = Add(AgentChatEntryKind::Plan, {}); added != nullptr) {
        added->steps = Move(steps);
    }
}

void AgentChat::ApplyRequest(AgentChatRequest&& request) noexcept {
    if (IsStopping()) {
        // 멈추라는 말과 엇갈린 물음이다. 사용자는 이미 정했다.
        StringBuilder<512> lines(allocator_);
        const auto written = dialect_->Answer(request, nullptr, {}, lines);
        static_cast<void>(Post(lines, written));
        return;
    }

    CloseText();
    request.number = ++lastNumber_;
    if (AgentChatEntry* tool = FindTool(request.tool.View()); tool != nullptr) {
        tool->tool->state = AgentChatToolState::Waiting;
        ++tool->revision;
    }

    if (request.kind == AgentChatRequestKind::Plan && !request.detail.IsEmpty()) {
        // 계획은 정한 뒤에도 읽을 수 있게 대화에 남긴다. 카드에는 단추만 있다.
        static_cast<void>(Add(AgentChatEntryKind::Answer, request.detail.View()));
    }

    const AgentChatOption* mode = Option(AgentChatMode::Option);
    bool allowed = IsClaude() && request.kind == AgentChatRequestKind::FileEdit &&
                   !request.files.IsEmpty() && mode != nullptr &&
                   mode->current.View() == AgentChatMode::Files;
    for (const AgentChatFileChange& file : request.files) {
        allowed = allowed && AgentChatMayEditFile(file.path.View(), directory_.View());
    }

    const uint64 number = request.number;
    if (auto kept = requests_.TryPushBack(Move(request)); !kept) {
        Log::Error(LogEditorAgent, "A question from the agent could not be kept ({Error})",
                   ErrorCodeName(kept.Error()));
        return;
    }

    if (allowed) {
        // 첫 답은 늘 한 번 허락이다(AgentChatReadClaudeAsk).
        Respond(number, 0, {}, false);
    }
}

void AgentChat::ApplyChosen(StringView option, bool refused) noexcept {
    if (choosing_.IsEmpty() || choosing_.View() != option) {
        return;
    }

    choosing_.Clear();
    if (refused) {
        // 다음에 띄울 때 같은 것을 다시 말하지 않는다.
        for (usize index = 0; index < wanted_.Size(); ++index) {
            if (wanted_[index].option.View() == option) {
                static_cast<void>(wanted_.TryRemoveAt(index));
                break;
            }
        }

        static_cast<void>(Add(AgentChatEntryKind::Notice, option, AgentChatFault::NotChanged));
    }

    RecordInfo();
    if (!TellWanted()) {
        TrySay();
    }
}

void AgentChat::ApplyTitle(StringView title) noexcept {
    const StringView given = title.TrimAscii();
    if (titleByUser_ || given.IsEmpty()) {
        return;
    }

    static_cast<void>(title_.TryAssign(given));
    RecordInfo();
}

void AgentChat::AskForTitle() noexcept {
    if (titleAsked_ || titleByUser_ || !link_.IsRunning()) {
        return;
    }

    titleAsked_ = true;
    for (const AgentChatEntry& entry : entries_) {
        if (entry.kind == AgentChatEntryKind::User) {
            StringBuilder<1024> lines(allocator_);
            const auto written =
                dialect_->NameChat(entry.text.View().LeftBytesAtCodePoint(TitleAboutBytes), lines);
            static_cast<void>(Post(lines, written));
            return;
        }
    }
}

void AgentChat::Finish(const AgentChatSignal& signal) noexcept {
    const bool working = IsWorking();
    const bool stopped = signal.cancelled || IsStopping();
    const bool failed = signal.fault != AgentChatFault::None && !stopped;
    if (failed && working) {
        CloseText();
        Log::Warning(LogEditorAgent, "The agent stopped: {Reason}", signal.text.View());
        static_cast<void>(Add(AgentChatEntryKind::Notice, signal.text.View(), signal.fault));
    }

    if (signal.restart) {
        link_.Stop();
        ready_ = false;
        choosing_.Clear();
        if (!started_) {
            session_.Clear();
        }

        started_ = false;
    }

    if (!working) {
        return;
    }

    turns_.Last().tokens = {signal.tokensRead, signal.tokensCached, signal.tokensWritten};
    EndTurn(stopped  ? AgentChatTurnState::Stopped
            : failed ? AgentChatTurnState::Failed
                     : AgentChatTurnState::Completed);
    if (!stopped && !failed) {
        AskForTitle();
    }
}

} // namespace rocks::editor
