#include "AgentChatLibrary.h"

#include "AgentChatLevelEdits.h"
#include "AgentChatMode.h"
#include "EditorAgentLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/SecureRandom.h>

namespace rocks::editor {

namespace {

bool MakeChatId(String& out) noexcept {
    constexpr StringView Digits = "0123456789abcdef";
    uint8 bytes[8];
    if (!platform::TryFillSecureRandom(bytes, sizeof(bytes))) {
        return false;
    }

    char text[sizeof(bytes) * 2];
    for (usize index = 0; index < sizeof(bytes); ++index) {
        text[index * 2] = Digits.Data()[bytes[index] >> 4];
        text[index * 2 + 1] = Digits.Data()[bytes[index] & 15];
    }

    return static_cast<bool>(out.TryAssign(StringView(text, sizeof(text))));
}

bool IsWorking(const AgentChatSession& chat) noexcept {
    return chat.Chat() != nullptr && chat.Chat()->IsWorking();
}

bool IsRunning(const AgentChatSession& chat) noexcept {
    return chat.Chat() != nullptr && chat.Chat()->IsRunning();
}

// 마지막 차례가 멈추거나 실패하지 않고 끝났는지다.
bool HasFinished(const AgentChat& chat) noexcept {
    return !chat.Turns().IsEmpty() &&
           (chat.LastState() == AgentChatTurnState::Completed || chat.EndedByDecline());
}

} // namespace

AgentChatLibrary::AgentChatLibrary(Allocator& allocator, AgentChatStore& store,
                                   AgentChatSessionHooks&& hooks) noexcept
    : allocator_(allocator), store_(store), hooks_(Move(hooks)), chats_(allocator),
      agents_(allocator), known_(allocator), agent_(allocator), mode_(allocator),
      search_(allocator) {
}

void AgentChatLibrary::Load() noexcept {
    current_ = nullptr;
    chats_.Clear();
    known_.Clear();
    ++revision_;
    Array<AgentChatRecord> records(allocator_);
    if (auto listed = store_.List(records); !listed) {
        Log::Error(LogEditorAgent, "The chats could not be read ({Error})",
                   ErrorCodeName(listed.Error()));
    }

    for (AgentChatRecord& record : records) {
        static_cast<void>(Add(Move(record), true));
    }

    if (auto read = store_.ReadOptions(known_); !read) {
        Log::Warning(LogEditorAgent, "The options of the agents could not be read ({Error})",
                     ErrorCodeName(read.Error()));
    }

    Sort();
}

AgentChatSession* AgentChatLibrary::Add(AgentChatRecord&& record, bool isSaved) noexcept {
    auto chat = UniquePtr<AgentChatSession>::TryMake(allocator_, allocator_, store_, hooks_,
                                                     Move(record), isSaved);
    AgentChatSession* made = chat ? chat.Value().Get() : nullptr;
    if (made == nullptr || !chats_.TryPushBack(Move(chat.Value()))) {
        Log::Error(LogEditorAgent, "A chat could not be kept ({Error})",
                   ErrorCodeName(ErrorCode::OutOfMemory));
        return nullptr;
    }

    return made;
}

void AgentChatLibrary::Sort() noexcept {
    ++revision_;
    chats_.Sort([](const UniquePtr<AgentChatSession>& left,
                   const UniquePtr<AgentChatSession>& right) noexcept {
        const AgentChatRecord& first = left->Record();
        const AgentChatRecord& second = right->Record();
        if (first.pinned != second.pinned) {
            return first.pinned;
        }

        return first.used == second.used
                   ? StringView::CompareBytes(first.id.View(), second.id.View()) < 0
                   : second.used < first.used;
    });
}

void AgentChatLibrary::SetAgents(Span<const AgentChatAgent> agents) noexcept {
    agents_.Clear();
    for (const AgentChatAgent& agent : agents) {
        AgentChatAgent copy(allocator_);
        if (copy.name.TryAssign(agent.name.View()) &&
            copy.command.TryAssign(agent.command.View())) {
            static_cast<void>(agents_.TryPushBack(Move(copy)));
        }
    }

    for (const UniquePtr<AgentChatSession>& chat : chats_) {
        CheckAgent(*chat);
    }

    ++revision_;
}

void AgentChatLibrary::CheckAgent(AgentChatSession& chat) noexcept {
    if (chat.Access() != AgentChatAccess::Open && chat.Access() != AgentChatAccess::OtherAgent) {
        return;
    }

    AgentChatAccess access = AgentChatAccess::OtherAgent;
    for (const AgentChatAgent& agent : agents_) {
        if (agent.name.View() == chat.Record().agent.View() &&
            agent.command.View() == chat.Record().command.View()) {
            access = AgentChatAccess::Open;
        }
    }

    chat.SetAccess(access);
}

void AgentChatLibrary::SetAgent(const AgentChatAgent& agent) noexcept {
    // 목록을 새로 읽었으면 같은 에이전트라도 대화를 연다.
    if (current_ != nullptr && agent_.name.View() == agent.name.View() &&
        agent_.command.View() == agent.command.View()) {
        return;
    }

    if (!agent_.name.TryAssign(agent.name.View()) ||
        !agent_.command.TryAssign(agent.command.View())) {
        agent_.name.Clear();
        agent_.command.Clear();
        return;
    }

    AgentChat* const before =
        current_ != nullptr && !current_->IsSaved() ? current_->Chat() : nullptr;
    New();
    // 아직 말하지 않은 대화에 쓰던 글은 새 에이전트에게 갈 글이다. 에이전트의 명령을 고치거나 다른
    // 에이전트를 골라도 남아야 한다.
    AgentChat* const now = current_ != nullptr ? current_->Chat() : nullptr;
    if (before != nullptr && now != nullptr && before != now && now->Draft().text.IsEmpty() &&
        now->Draft().attachments.IsEmpty()) {
        now->Draft().text = Move(before->Draft().text);
        now->Draft().attachments = Move(before->Draft().attachments);
        before->Draft().text.Clear();
        before->Draft().attachments.Clear();
    }
}

void AgentChatLibrary::SetDefaultMode(StringView mode) noexcept {
    if (mode_.View() == mode) {
        return;
    }

    static_cast<void>(mode_.TryAssign(mode));
    // 아직 말하지 않은 대화는 새 기본값을 따른다.
    if (current_ != nullptr && !current_->IsSaved()) {
        ShowKnownOptions(*current_, true);
    }
}

AgentChatSession* AgentChatLibrary::Create() noexcept {
    AgentChatRecord record(allocator_);
    if (!MakeChatId(record.id) || !record.agent.TryAssign(agent_.name.View()) ||
        !record.command.TryAssign(agent_.command.View())) {
        Log::Error(LogEditorAgent, "A new chat could not be made");
        return nullptr;
    }

    // 목록의 맨 앞에 오게 한다.
    record.created = hooks_.clock.now();
    record.used = record.created;
    AgentChatSession* made = Add(Move(record), false);
    if (made != nullptr) {
        Open(*made);
        ShowKnownOptions(*made, true);
    }

    return made;
}

void AgentChatLibrary::New() noexcept {
    for (const UniquePtr<AgentChatSession>& chat : chats_) {
        if (!chat->IsSaved() && chat->Record().agent.View() == agent_.name.View() &&
            chat->Record().command.View() == agent_.command.View() && chat->Chat() != nullptr &&
            chat->Chat()->Turns().IsEmpty() && chat->Chat()->Waiting().IsEmpty()) {
            current_ = chat.Get();
            ++revision_;
            return;
        }
    }

    if (AgentChatSession* made = Create(); made != nullptr) {
        current_ = made;
    }

    Sort();
}

void AgentChatLibrary::Open(AgentChatSession& chat) noexcept {
    if (auto opened = chat.Open(); !opened) {
        Log::Error(LogEditorAgent, "The chat {Chat} could not be opened ({Error})",
                   chat.Record().id.View(), ErrorCodeName(opened.Error()));
        chat.SetAccess(AgentChatAccess::Unreadable);
    }
}

void AgentChatLibrary::Select(AgentChatSession& chat) noexcept {
    const bool opened = chat.Chat() != nullptr;
    Open(chat);
    if (!opened) {
        CheckAgent(chat);
        ShowKnownOptions(chat, false);
    }

    current_ = &chat;
    if (chat.Chat() != nullptr) {
        chat.Chat()->MarkSeen();
    }

    ++revision_;
}

void AgentChatLibrary::SetWatched(bool watched) noexcept {
    if (watched == isWatched_) {
        return;
    }

    isWatched_ = watched;
    AgentChat* const talk = current_ != nullptr ? current_->Chat() : nullptr;
    if (watched && talk != nullptr && talk->IsUnseen()) {
        talk->MarkSeen();
        ++revision_;
    }
}

bool AgentChatLibrary::Delete(AgentChatSession& chat) noexcept {
    if (!chat.Erase()) {
        return false;
    }

    const bool shown = current_ == &chat;
    current_ = shown ? nullptr : current_;
    for (usize index = 0; index < chats_.Size(); ++index) {
        if (chats_[index].Get() == &chat) {
            static_cast<void>(chats_.TryRemoveAt(index));
            break;
        }
    }

    ++revision_;
    if (shown) {
        New();
    }

    return true;
}

bool AgentChatLibrary::SetPinned(AgentChatSession& chat, bool pinned) noexcept {
    const bool changed = chat.SetPinned(pinned);
    Sort();
    return changed;
}

bool AgentChatLibrary::Rename(AgentChatSession& chat, StringView title) noexcept {
    const bool changed = chat.Rename(title);
    Sort();
    return changed;
}

bool AgentChatLibrary::TakeOver(AgentChatSession& chat) noexcept {
    if (auto taken = chat.TakeOver(); !taken) {
        if (taken.Error() != ErrorCode::Busy) {
            Log::Error(LogEditorAgent, "The chat {Chat} could not be taken over ({Error})",
                       chat.Record().id.View(), ErrorCodeName(taken.Error()));
        }

        return false;
    }

    CheckAgent(chat);
    ShowKnownOptions(chat, false);
    ++revision_;
    return chat.Access() != AgentChatAccess::OtherEditor;
}

void AgentChatLibrary::Adopt(AgentChatSession& chat) noexcept {
    chat.Adopt(agent_.name.View(), agent_.command.View());
    ShowKnownOptions(chat, true);
    ++revision_;
}

usize AgentChatLibrary::BusyCount() const noexcept {
    usize count = 0;
    for (const UniquePtr<AgentChatSession>& chat : chats_) {
        count += IsWorking(*chat) && chat->Chat()->Requests().IsEmpty() ? 1 : 0;
    }

    return count;
}

usize AgentChatLibrary::WorkingCount() const noexcept {
    usize count = 0;
    for (const UniquePtr<AgentChatSession>& chat : chats_) {
        count += IsWorking(*chat) ? 1 : 0;
    }

    return count;
}

bool AgentChatLibrary::MakeRoom(const AgentChatSession& chat) noexcept {
    if (IsRunning(chat)) {
        return true;
    }

    usize running = 0;
    AgentChatSession* oldest = nullptr;
    for (const UniquePtr<AgentChatSession>& other : chats_) {
        if (!IsRunning(*other)) {
            continue;
        }

        ++running;
        if (!IsWorking(*other) && other->Chat()->CanResume() &&
            (oldest == nullptr || other->idleSince < oldest->idleSince)) {
            oldest = other.Get();
        }
    }

    if (running < MaxRunning) {
        return true;
    }

    if (oldest == nullptr) {
        return false;
    }

    oldest->Chat()->EndNow();
    return true;
}

bool AgentChatLibrary::Send(StringView text, Array<AgentChatAttachment>&& attachments) noexcept {
    if (current_ == nullptr || current_->Chat() == nullptr ||
        current_->Access() != AgentChatAccess::Open) {
        return false;
    }

    AgentChat& chat = *current_->Chat();
    if (text.TrimAscii().IsEmpty() && attachments.IsEmpty()) {
        return false;
    }

    const bool waits = chat.IsWorking() || BusyCount() >= MaxWorking || !MakeRoom(*current_);
    const bool sent =
        waits ? chat.Enqueue(text, Move(attachments)) : chat.Send(text, Move(attachments));
    current_->mayContinue = current_->mayContinue || sent;
    if (sent) {
        Sort();
    }

    return sent;
}

void AgentChatLibrary::Continue(AgentChatSession& chat) noexcept {
    chat.mayContinue = true;
}

void AgentChatLibrary::WarmUp() noexcept {
    // 다른 에이전트는 프로젝트의 설정을 읽으므로 사용자가 말할 때 띄운다.
    if (current_ != nullptr && current_->Record().command.IsEmpty()) {
        StartProgram();
    }
}

void AgentChatLibrary::StartProgram() noexcept {
    if (current_ == nullptr || current_->Chat() == nullptr ||
        current_->Access() != AgentChatAccess::Open) {
        return;
    }

    if (MakeRoom(*current_)) {
        current_->Chat()->WarmUp();
    }
}

void AgentChatLibrary::Reconnect() noexcept {
    if (current_ == nullptr || current_->Chat() == nullptr) {
        return;
    }

    AgentChat& chat = *current_->Chat();
    chat.EndNow();
    chat.ClearProblem();
    StartProgram();
    current_->reconnectedAt = chat.IsRunning() ? hooks_.clock.milliseconds() : 0;
}

AgentChatEditorLink AgentChatLibrary::EditorLink(const AgentChatSession& chat) const noexcept {
    if (chat.connection != 0) {
        return AgentChatEditorLink::Connected;
    }

    const bool waits = IsRunning(chat) && chat.reconnectedAt != 0 &&
                       hooks_.clock.milliseconds() - chat.reconnectedAt < ReconnectWaitMilliseconds;
    return waits ? AgentChatEditorLink::Connecting : AgentChatEditorLink::None;
}

void AgentChatLibrary::EndAll() noexcept {
    for (const UniquePtr<AgentChatSession>& chat : chats_) {
        if (chat->Chat() != nullptr) {
            chat->mayContinue = false;
            chat->Chat()->EndNow();
        }
    }
}

void AgentChatLibrary::StopAll() noexcept {
    for (const UniquePtr<AgentChatSession>& chat : chats_) {
        // 자리가 나도 기다리던 말이 스스로 가지 않는다.
        chat->mayContinue = false;
        // 이미 멈추는 중이면 한 번 더 부르지 않는다. 부르면 정리하지 못하고 끝난다.
        if (AgentChat* const talk = chat->Chat(); talk != nullptr && !talk->IsStopping()) {
            talk->Stop();
        }
    }
}

void AgentChatLibrary::Update() noexcept {
    const uint64 now = hooks_.clock.milliseconds();
    for (const UniquePtr<AgentChatSession>& chat : chats_) {
        if (chat->Chat() != nullptr) {
            UpdateChat(*chat, now);
        }
    }

    ReadOneForSearch();
}

void AgentChatLibrary::UpdateChat(AgentChatSession& chat, uint64 now) noexcept {
    AgentChat& talk = *chat.Chat();
    talk.Update();
    chat.DropSavedPictures();
    if (talk.IsWorking()) {
        chat.idleSince = 0;
        chat.wasWorking = true;
    } else if (chat.idleSince == 0) {
        chat.idleSince = now;
        // 멈추거나 실패한 뒤에는 사용자가 다시 보낼 때까지 기다린다.
        chat.mayContinue = chat.mayContinue && (HasFinished(talk) || talk.Turns().IsEmpty());
        if (&chat == current_ && isWatched_) {
            talk.MarkSeen();
        }

        ++revision_;
    }

    if (ShouldTellNoEditor(chat, now)) {
        chat.toldNoEditor = true;
        talk.Report(AgentChatFault::NoEditor, {});
    }

    if (talk.OptionsRevision() != chat.optionsSeen) {
        chat.optionsSeen = talk.OptionsRevision();
        Remember(chat);
    }

    if (chat.mayContinue && !talk.IsWorking() && !talk.Waiting().IsEmpty() &&
        BusyCount() < MaxWorking && MakeRoom(chat)) {
        chat.mayContinue = talk.SendWaiting();
        chat.idleSince = chat.mayContinue ? 0 : now;
    }

    if (!talk.IsWorking() && talk.IsRunning() && &chat != current_ && talk.CanResume() &&
        now - chat.idleSince >= IdleProgramMilliseconds) {
        talk.EndNow();
    }
}

bool AgentChatLibrary::ShouldTellNoEditor(const AgentChatSession& chat, uint64 now) const noexcept {
    // Claude Code는 연결하지 못한 것을 스스로 알리지만 ACP에는 그런 말이 없다.
    const AgentChat* const talk = chat.Chat();
    return talk != nullptr && !talk->IsWorking() && chat.wasWorking && !chat.wasConnected &&
           !chat.toldNoEditor && !chat.Record().command.IsEmpty() && chat.idleSince != 0 &&
           now - math::Max(chat.idleSince, chat.startedAt) >= ConnectWaitMilliseconds &&
           HasFinished(*talk);
}

bool AgentChatLibrary::NeedsUpdate() const noexcept {
    const uint64 now = hooks_.clock.milliseconds();
    for (const UniquePtr<AgentChatSession>& chat : chats_) {
        const AgentChat* talk = chat->Chat();
        if (ShouldTellNoEditor(*chat, now)) {
            return true;
        }

        if (talk != nullptr &&
            (talk->HasEvents() || (chat->mayContinue && !talk->IsWorking() &&
                                   !talk->Waiting().IsEmpty() && BusyCount() < MaxWorking))) {
            return true;
        }

        bool read = true;
        if (!search_.IsEmpty() && !chat->Contains(search_.View(), read) && !read) {
            return true;
        }
    }

    return false;
}

void AgentChatLibrary::SetSearch(StringView text) noexcept {
    if (search_.View() != text.TrimAscii()) {
        static_cast<void>(search_.TryAssign(text.TrimAscii()));
        ++revision_;
    }
}

bool AgentChatLibrary::Matches(const AgentChatSession& chat) const noexcept {
    bool read = false;
    return search_.IsEmpty() || chat.Contains(search_.View(), read);
}

void AgentChatLibrary::ReadOneForSearch() noexcept {
    if (search_.IsEmpty()) {
        return;
    }

    for (const UniquePtr<AgentChatSession>& chat : chats_) {
        bool read = false;
        if (!chat->Contains(search_.View(), read) && !read) {
            chat->ReadWords();
            ++revision_;
            return;
        }
    }
}

AgentChatKnownOptions* AgentChatLibrary::KnownOptions(StringView agent, bool make) noexcept {
    for (AgentChatKnownOptions& known : known_) {
        if (known.agent.View() == agent) {
            return &known;
        }
    }

    AgentChatKnownOptions known(allocator_);
    if (!make || !known.agent.TryAssign(agent) || !known_.TryPushBack(Move(known))) {
        return nullptr;
    }

    return &known_.Last();
}

void AgentChatLibrary::Remember(const AgentChatSession& chat) noexcept {
    AgentChatKnownOptions* known = KnownOptions(chat.Record().agent.View(), true);
    if (known == nullptr) {
        return;
    }

    Array<AgentChatOption> options(allocator_);
    for (const AgentChatOption& option : chat.Chat()->Options()) {
        auto copy = option.TryClone(allocator_);
        if (!copy) {
            return;
        }

        // 묻지 않는 모드는 그 대화에서만 산다. 다음에 여는 대화에 보이지 않게 한다.
        for (usize index = 0; copy.Value().current.View() == AgentChatMode::Bypass &&
                              index < copy.Value().choices.Size();
             ++index) {
            static_cast<void>(
                copy.Value().current.TryAssign(copy.Value().choices[index].value.View()));
        }

        if (!options.TryPushBack(Move(copy.Value()))) {
            return;
        }
    }

    Array<AgentChatPick> picks(allocator_);
    if (!chat.Chat()->CopyPicks(picks)) {
        return;
    }

    known->options = Move(options);
    known->picks = Move(picks);
    store_.SaveOptions(known_.View());
}

void AgentChatLibrary::ShowKnownOptions(AgentChatSession& chat, bool usePicks) noexcept {
    AgentChat* talk = chat.Chat();
    if (talk == nullptr) {
        return;
    }

    const bool claude = chat.Record().command.IsEmpty();
    const StringView mode = mode_.IsEmpty() ? AgentChatMode::Level : mode_.View();
    const AgentChatKnownOptions* known = KnownOptions(chat.Record().agent.View(), false);
    // 저장한 모드가 없는 대화(묻지 않는 모드로 끝난 것 등)도 설정의 기본값에서 시작한다. 기억해 둔
    // 목록의 지금 값은 다른 대화의 것이다.
    const StringView own = claude ? AgentChatMode::Option : AgentChatLevelEdits::Option;
    const bool usesDefault = usePicks || talk->WantedValue(own).IsEmpty();
    if (talk->OptionsRevision() == 0) {
        Array<AgentChatOption> options(allocator_);
        for (usize index = 0; known != nullptr && index < known->options.Size(); ++index) {
            if (auto copy = known->options[index].TryClone(allocator_); copy) {
                static_cast<void>(options.TryPushBack(Move(copy.Value())));
            }
        }

        if (options.IsEmpty() && claude) {
            static_cast<void>(AddAgentChatModes(mode, true, options));
        } else if (!claude) {
            static_cast<void>(AddAgentChatLevelEdits(AgentChatLevelEdits::Allow, options));
        }

        for (AgentChatOption& option : options) {
            if (claude && option.id.View() == own) {
                static_cast<void>(option.current.TryAssign(mode));
            }
        }

        talk->SetOptions(Move(options));
    }

    if (!usesDefault) {
        return;
    }

    for (usize index = 0; usePicks && known != nullptr && index < known->picks.Size(); ++index) {
        const AgentChatPick& pick = known->picks[index];
        if (pick.option.View() != own) {
            static_cast<void>(talk->Choose(pick.option.View(), pick.value.View()));
        }
    }

    // 모드는 앞 대화에서 이어받지 않는다. 설정의 기본값에서 시작한다.
    if (claude) {
        static_cast<void>(talk->Choose(own, mode));
    } else {
        // 에이전트의 모드로 옮길 수 없으므로 레벨을 묻지 않고 고쳐도 되는지만 따른다.
        const bool asks = mode == AgentChatMode::Manual || mode == AgentChatMode::Plan;
        static_cast<void>(
            talk->Choose(own, asks ? AgentChatLevelEdits::Ask : AgentChatLevelEdits::Allow));
    }
}

bool AgentChatLibrary::Connect(uint64 connection, StringView token) noexcept {
    for (const UniquePtr<AgentChatSession>& chat : chats_) {
        if (chat->Owns(token)) {
            if (chat->connection != 0) {
                return false;
            }

            chat->connection = connection;
            chat->wasConnected = true;
            chat->reconnectedAt = 0;
            ++revision_;
            return true;
        }
    }

    return false;
}

void AgentChatLibrary::Disconnect(uint64 connection) noexcept {
    for (const UniquePtr<AgentChatSession>& chat : chats_) {
        if (chat->connection == connection) {
            chat->connection = 0;
            ++revision_;
        }
    }
}

AgentChat* AgentChatLibrary::ChatOf(uint64 connection) noexcept {
    for (const UniquePtr<AgentChatSession>& chat : chats_) {
        if (connection != 0 && chat->connection == connection) {
            return chat->Chat();
        }
    }

    return nullptr;
}

AgentChat* AgentChatLibrary::PlanningChat() noexcept {
    for (const UniquePtr<AgentChatSession>& chat : chats_) {
        if (IsWorking(*chat) && chat->Chat()->Gate() == AgentChatGate::ReadOnly) {
            return chat->Chat();
        }
    }

    return nullptr;
}

} // namespace rocks::editor
