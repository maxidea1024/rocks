#include "AgentChatSession.h"

#include "AgentChatMode.h"
#include "EditorAgentLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/SecureRandom.h>

namespace rocks::editor {

namespace {

constexpr usize TokenBytes = 32;

// 아무도 짐작할 수 없는 글이다. 난수를 얻지 못하면 비운다.
void MakeToken(String& out) noexcept {
    constexpr StringView Digits = "0123456789abcdef";
    uint8 bytes[TokenBytes / 2];
    out.Clear();
    if (!platform::TryFillSecureRandom(bytes, sizeof(bytes))) {
        return;
    }

    char text[TokenBytes];
    for (usize index = 0; index < sizeof(bytes); ++index) {
        text[index * 2] = Digits.Data()[bytes[index] >> 4];
        text[index * 2 + 1] = Digits.Data()[bytes[index] & 15];
    }

    static_cast<void>(out.TryAssign(StringView(text, TokenBytes)));
}

} // namespace

AgentChatSession::AgentChatSession(Allocator& allocator, AgentChatStore& store,
                                   const AgentChatSessionHooks& hooks, AgentChatRecord&& record,
                                   bool isSaved) noexcept
    : allocator_(allocator), store_(store), hooks_(hooks), record_(Move(record)), token_(allocator),
      words_(allocator), saving_(allocator), wordsRead_(!isSaved), saved_(isSaved) {
}

AgentChatSession::~AgentChatSession() noexcept {
    if (chat_) {
        // 끝을 기록하고 미룬 답을 거둔다.
        chat_->EndNow();
        chat_->SetJournal(nullptr);
    }
}

Result<void> AgentChatSession::Open() noexcept {
    if (chat_) {
        return Result<void>::Success();
    }

    auto link = hooks_.makeLink.Execute();
    if (!link) {
        return Result<void>::Failure(link.Error());
    }

    auto chat = UniquePtr<AgentChat>::TryMake(
        allocator_, allocator_, *link.Value(),
        AgentChat::Prepare::CreateRaw(this, &AgentChatSession::Prepare), hooks_.clock);
    if (!chat) {
        return Result<void>::Failure(chat.Error());
    }

    if (saved_) {
        if (auto locked = store_.Lock(record_, lock_); !locked) {
            access_ = AgentChatAccess::OtherEditor;
        }

        // 목록을 읽은 뒤에 다른 에디터가 이어 말했을 수 있다. 읽지 못하면 아는 것으로 연다.
        static_cast<void>(store_.Read(record_));
        AgentChatLog log(allocator_);
        if (auto read = store_.ReadLog(record_, log); !read) {
            Log::Warning(LogEditorAgent, "The chat {Chat} could not be opened ({Error})",
                         record_.id.View(), ErrorCodeName(read.Error()));
            access_ = AgentChatAccess::Unreadable;
        } else {
            if (log.lost != 0) {
                Log::Warning(LogEditorAgent, "The chat {Chat} has {Count} damaged lines",
                             record_.id.View(), log.lost);
            }

            if (log.version > AgentChatArchiveVersion) {
                access_ = AgentChatAccess::NewerVersion;
            }

            chat.Value()->Restore(Move(log.turns), Move(log.entries), record_.session.View(),
                                  record_.title.View(), record_.titleByUser);
            if (log.lost != 0) {
                StringBuilder<32> count(allocator_);
                count << log.lost;
                chat.Value()->Report(AgentChatFault::Damaged, count.View());
            }

            Array<AgentChatWaiting> waiting(allocator_);
            if (auto kept = store_.ReadWaiting(record_, waiting); !kept) {
                Log::Warning(LogEditorAgent,
                             "The unsent messages of the chat {Chat} could not be read ({Error})",
                             record_.id.View(), ErrorCodeName(kept.Error()));
                chat.Value()->Report(AgentChatFault::Damaged, "1");
            } else if (!waiting.IsEmpty()) {
                chat.Value()->RestoreWaiting(Move(waiting));
            }
        }
    }

    link_ = Move(link.Value());
    chat_ = Move(chat.Value());
    for (const AgentChatPick& pick : record_.picks) {
        static_cast<void>(chat_->Choose(pick.option.View(), pick.value.View()));
    }

    chat_->SetJournal(this);
    return Result<void>::Success();
}

Result<void> AgentChatSession::TakeOver() noexcept {
    if (access_ != AgentChatAccess::OtherEditor) {
        return Result<void>::Success();
    }

    if (auto locked = store_.Lock(record_, lock_); !locked) {
        return locked;
    }

    if (chat_) {
        chat_->SetJournal(nullptr);
        chat_->EndNow();
    }

    chat_ = {};
    link_ = {};
    access_ = AgentChatAccess::Open;
    return Open();
}

AgentChatProblem AgentChatSession::Prepare(AgentChatCommand& command) noexcept {
    connection = 0;
    wasConnected = false;
    toldNoEditor = false;
    startedAt = hooks_.clock.milliseconds();
    MakeToken(token_);
    if (token_.IsEmpty() || !command.token.TryAssign(token_.View())) {
        return AgentChatProblem::Failed;
    }

    return hooks_.prepare.Execute(record_, command);
}

bool AgentChatSession::Owns(StringView token) const noexcept {
    return link_ && link_->IsRunning() && !token_.IsEmpty() && token_.View() == token;
}

void AgentChatSession::Adopt(StringView agent, StringView command) noexcept {
    if (!record_.agent.TryAssign(agent) || !record_.command.TryAssign(command)) {
        return;
    }

    record_.session.Clear();
    record_.picks.Clear();
    if (chat_) {
        chat_->ForgetSession();
    }

    access_ = AgentChatAccess::Open;
    Save();
}

template <typename Change>
bool AgentChatSession::ChangeClosed(Change&& change) noexcept {
    platform::FileLock lock;
    if (!store_.Lock(record_, lock)) {
        return false;
    }

    static_cast<void>(store_.Read(record_));
    change();
    Save();
    // 다 쓰기 전에 잠금을 놓으면 다른 에디터가 앞 내용을 읽는다.
    store_.Flush();
    return true;
}

bool AgentChatSession::Rename(StringView title) noexcept {
    if (access_ == AgentChatAccess::OtherEditor) {
        return false;
    }

    if (chat_) {
        chat_->Rename(title);
        return true;
    }

    return ChangeClosed([&]() noexcept {
        record_.titleByUser = !title.TrimAscii().IsEmpty();
        static_cast<void>(record_.title.TryAssign(title.TrimAscii()));
    });
}

bool AgentChatSession::SetPinned(bool pinned) noexcept {
    if (access_ == AgentChatAccess::OtherEditor) {
        return false;
    }

    if (chat_) {
        record_.pinned = pinned;
        Save();
        return true;
    }

    return ChangeClosed([&]() noexcept { record_.pinned = pinned; });
}

bool AgentChatSession::Erase() noexcept {
    if (saved_ && !store_.Lock(record_, lock_)) {
        return false;
    }

    if (chat_) {
        chat_->SetJournal(nullptr);
        chat_->EndNow();
    }

    lock_.Release();
    if (saved_) {
        store_.Remove(record_);
        saved_ = false;
    }

    return true;
}

void AgentChatSession::Save() noexcept {
    if (saved_ && access_ != AgentChatAccess::OtherEditor &&
        access_ != AgentChatAccess::NewerVersion) {
        store_.SaveRecord(record_);
    }
}

void AgentChatSession::OnInfo(const AgentChat& chat) noexcept {
    record_.titleByUser = chat.IsTitleByUser();
    const StringView session = chat.Session();
    static_cast<void>(record_.title.TryAssign(chat.Title()));
    static_cast<void>(
        record_.session.TryAssign(IsAgentChatSessionId(session) ? session : StringView()));
    Array<AgentChatPick> picks(allocator_);
    if (chat.CopyPicks(picks)) {
        record_.picks = Move(picks);
    }

    Save();
}

void AgentChatSession::OnTurn(const AgentChat& chat, const AgentChatTurn& turn) noexcept {
    StartRecord(turn.when);
    StringBuilder<512> lines(allocator_);
    if (WriteAgentChatTurn(turn, lines)) {
        store_.AppendLog(record_, lines.View());
    }

    record_.used = turn.when;
    OnInfo(chat);
}

void AgentChatSession::StartRecord(DateTime when) noexcept {
    if (saved_) {
        return;
    }

    saved_ = true;
    record_.created = when;
    if (!store_.Lock(record_, lock_)) {
        Log::Warning(LogEditorAgent, "The chat {Chat} could not be locked", record_.id.View());
    }

    StringBuilder<512> header(allocator_);
    if (WriteAgentChatHeader(record_, header)) {
        store_.AppendLog(record_, header.View());
    }
}

void AgentChatSession::OnWaiting(const AgentChat& chat) noexcept {
    if (!saved_) {
        // 자리가 없어 첫 말부터 기다리는 대화다.
        StartRecord(hooks_.clock.now());
        OnInfo(chat);
    }

    if (access_ == AgentChatAccess::Open) {
        store_.SaveWaiting(record_, chat.Waiting());
    }
}

void AgentChatSession::OnEntry(const AgentChat&, const AgentChatEntry& entry) noexcept {
    for (const AgentChatFileChange& file : entry.files) {
        keptFileBytes_ += file.before.ByteCount() + file.after.ByteCount();
    }

    StringBuilder<2048> line(allocator_);
    if (WriteAgentChatEntry(entry, keptFileBytes_ <= MaxKeptFileBytes, line)) {
        store_.AppendLog(record_, line.View());
        SavePictures(entry);
    }

    if (wordsRead_) {
        AddWords(entry);
    }
}

void AgentChatSession::SavePictures(const AgentChatEntry& entry) noexcept {
    for (usize index = 0; index < entry.attachments.Size(); ++index) {
        const Span<const uint8> png = entry.attachments[index].image.View();
        const uint64 ticket =
            png.IsEmpty() ? 0 : store_.SavePicture(record_, entry.number, index, png);
        if (ticket != 0) {
            // 기억하지 못하면 그림이 메모리에 남을 뿐이다.
            static_cast<void>(saving_.TryPushBack({.entry = entry.number,
                                                   .ticket = ticket,
                                                   .index = index,
                                                   .byteCount = png.Size()}));
        }
    }
}

void AgentChatSession::DropSavedPictures() noexcept {
    for (usize at = saving_.Size(); chat_ && at > 0; --at) {
        const SavingPicture& picture = saving_[at - 1];
        const Optional<bool> isSaved = store_.IsPictureSaved(record_, picture.entry, picture.index,
                                                             picture.ticket, picture.byteCount);
        // 적지 못한 그림은 메모리에 남긴다.
        if (isSaved && (!*isSaved || chat_->DropPicture(picture.entry, picture.index))) {
            static_cast<void>(saving_.TryRemoveAt(at - 1));
        }
    }
}

Result<void> AgentChatSession::ReadPicture(uint64 entry, usize index, Array<uint8>& out) noexcept {
    return store_.ReadPicture(record_, entry, index, out);
}

void AgentChatSession::AddWords(const AgentChatEntry& entry) noexcept {
    if (entry.kind == AgentChatEntryKind::User || entry.kind == AgentChatEntryKind::Answer) {
        static_cast<void>(words_.TryAppend(entry.text.View()) && words_.TryAppend("\n"));
    }
}

void AgentChatSession::ReadWords() noexcept {
    if (wordsRead_) {
        return;
    }

    wordsRead_ = true;
    if (chat_) {
        for (const AgentChatEntry& entry : chat_->Entries()) {
            AddWords(entry);
        }

        return;
    }

    AgentChatLog log(allocator_);
    if (store_.ReadLog(record_, log)) {
        for (const AgentChatEntry& entry : log.entries) {
            AddWords(entry);
        }
    }
}

bool AgentChatSession::Contains(StringView text, bool& isRead) const noexcept {
    isRead = wordsRead_;
    return record_.title.View().Contains(text) || words_.View().Contains(text);
}

} // namespace rocks::editor
