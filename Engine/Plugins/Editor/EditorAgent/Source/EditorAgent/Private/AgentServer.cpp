#include "AgentServer.h"

#include "EditorAgentLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Move.h>

namespace rocks::editor {

namespace {

constexpr usize AgentReadBytes = 16 * 1024;
// 붙다 만 상대가 이어질 때 쉬는 시간이다.
constexpr uint32 AgentAcceptRetryMilliseconds = 100;

} // namespace

AgentServer::AgentServer(Allocator& allocator, void (*queued)() noexcept) noexcept
    : allocator_(allocator), queued_(queued),
      slots_{Slot(allocator), Slot(allocator), Slot(allocator), Slot(allocator), Slot(allocator),
             Slot(allocator), Slot(allocator), Slot(allocator), Slot(allocator), Slot(allocator)},
      incoming_(allocator) {
    static_assert(MaxConnections == 10, "the slots_ initializer lists every slot");
    for (Slot& slot : slots_) {
        slot.server = this;
    }
}

AgentServer::~AgentServer() noexcept {
    Close();
}

Result<void> AgentServer::Open() noexcept {
    if (listener_.IsOpen()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const platform::FileStatus opened =
        listener_.Open(AgentChannelPrefix.Data(), AgentChannelPrefix.ByteCount());
    if (opened.code != platform::FileCode::Success) {
        return Result<void>::Failure(FileErrorCode(opened));
    }

    stopping_ = false;
    platform::ThreadOptions options;
    options.name = "EditorAgentAccept";
    if (acceptThread_.Start(&AcceptThread, this, options) != platform::ThreadStatus::Success) {
        listener_.Close();
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    return Result<void>::Success();
}

void AgentServer::Close() noexcept {
    if (!listener_.IsOpen()) {
        return;
    }

    {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        stopping_ = true;
        // 읽는 스레드를 깨우기만 한다. 닫는 일은 그 스레드가 한다.
        for (Slot& slot : slots_) {
            if (slot.phase == Phase::Active) {
                slot.connection.Shutdown();
            }
        }

        changed_.NotifyAll();
    }

    listener_.Shutdown();
    if (acceptThread_.IsJoinable()) {
        static_cast<void>(acceptThread_.Join());
    }

    // 받는 스레드가 끝났으므로 새 연결이 생기지 않는다.
    for (Slot& slot : slots_) {
        JoinSlot(slot);
    }

    listener_.Close();
    incoming_.Clear();
}

bool AgentServer::TryTake(AgentEvent& event) noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    if (incoming_.IsEmpty()) {
        return false;
    }

    event = Move(incoming_[0]);
    // 앞에서 지우기는 할당하지 않고 범위도 맞으므로 실패하지 않는다.
    static_cast<void>(incoming_.TryRemoveAt(0));
    changed_.NotifyAll();
    return true;
}

bool AgentServer::HasEvents() const noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    return !incoming_.IsEmpty();
}

Result<void> AgentServer::Send(uint64 connection, StringView line) noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    for (Slot& slot : slots_) {
        if (slot.phase != Phase::Active || slot.number != connection) {
            continue;
        }

        if (slot.outgoing.ByteCount() + line.ByteCount() >= MaxQueuedAnswerBytes) {
            slot.connection.Shutdown();
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        // 줄이 반만 들어가면 뒤 메시지까지 깨지므로, 덧붙이지 못하면 연결을 끊는다.
        auto added = slot.outgoing.TryAppend(line);
        if (added) {
            added = slot.outgoing.TryAppend("\n");
        }

        if (!added) {
            slot.connection.Shutdown();
        }

        changed_.NotifyAll();
        return added;
    }

    return Result<void>::Success();
}

void AgentServer::Disconnect(uint64 connection) noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    for (Slot& slot : slots_) {
        if (slot.phase == Phase::Active && slot.number == connection) {
            // 읽는 스레드가 깨어나 정리한다.
            slot.connection.Shutdown();
        }
    }
}

void AgentServer::AcceptThread(void* server) noexcept {
    static_cast<AgentServer*>(server)->Accept();
}

void AgentServer::ReadThread(void* slot) noexcept {
    Slot& owned = *static_cast<Slot*>(slot);
    owned.server->Read(owned);
}

void AgentServer::WriteThread(void* slot) noexcept {
    Slot& owned = *static_cast<Slot*>(slot);
    owned.server->Write(owned);
}

void AgentServer::JoinSlot(Slot& slot) noexcept {
    platform::Thread* const threads[] = {&slot.writer, &slot.reader};
    for (platform::Thread* thread : threads) {
        if (thread->IsJoinable()) {
            static_cast<void>(thread->Join());
        }
    }
}

AgentServer::Slot* AgentServer::FindFreeSlot() noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    for (Slot& slot : slots_) {
        if (slot.phase == Phase::Free) {
            return &slot;
        }
    }

    return nullptr;
}

void AgentServer::Accept() noexcept {
    for (;;) {
        platform::LocalConnection next;
        const platform::FileStatus accepted = listener_.Accept(next);
        if (accepted.code == platform::FileCode::NotOpen) {
            return;
        }

        if (accepted.code != platform::FileCode::Success) {
            // 붙다 만 상대다. 같은 실패가 이어져도 CPU를 쓰지 않게 잠깐 쉰다.
            platform::LockGuard<platform::Mutex> lock(mutex_);
            if (!stopping_) {
                static_cast<void>(changed_.Wait(mutex_, AgentAcceptRetryMilliseconds));
            }

            continue;
        }

        // 빈 자리는 이 스레드만 채우므로 잠금을 놓아도 그대로 비어 있다.
        Slot* slot = FindFreeSlot();
        if (slot == nullptr) {
            Log::Warning(LogEditorAgent,
                         "Refused an agent because {Count} agents are already connected",
                         MaxConnections);
            continue;
        }

        if (!StartSlot(*slot, Move(next))) {
            return;
        }
    }
}

bool AgentServer::StartSlot(Slot& slot, platform::LocalConnection&& connection) noexcept {
    // 앞 연결의 스레드는 자리를 비운 뒤 곧 끝난다.
    JoinSlot(slot);
    {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        if (stopping_) {
            return false;
        }

        slot.connection = Move(connection);
        slot.outgoing.Clear();
        slot.number = ++lastNumber_;
        slot.phase = Phase::Active;
        slot.writerRunning = true;
    }

    platform::ThreadOptions options;
    options.name = "EditorAgentWrite";
    const bool writes =
        slot.writer.Start(&WriteThread, &slot, options) == platform::ThreadStatus::Success;
    options.name = "EditorAgentRead";
    if (writes &&
        slot.reader.Start(&ReadThread, &slot, options) == platform::ThreadStatus::Success) {
        return true;
    }

    // 이 연결만 버린다. 쓰는 스레드가 돌고 있으면 Closing을 보고 끝난다.
    {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        slot.phase = Phase::Closing;
        slot.connection.Shutdown();
        changed_.NotifyAll();
    }

    JoinSlot(slot);
    slot.connection.Close();
    platform::LockGuard<platform::Mutex> lock(mutex_);
    slot.writerRunning = false;
    slot.phase = Phase::Free;
    return !stopping_;
}

bool AgentServer::Queue(AgentEventKind kind, uint64 connection, StringView message) noexcept {
    AgentEvent event(allocator_);
    event.kind = kind;
    event.connection = connection;
    if (!event.message.TryAssign(message)) {
        return false;
    }

    {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        while (!stopping_ && incoming_.Size() >= MaxQueuedEvents) {
            static_cast<void>(changed_.Wait(mutex_));
        }

        if (stopping_ || !incoming_.TryPushBack(Move(event))) {
            return false;
        }
    }

    if (queued_ != nullptr) {
        queued_();
    }

    return true;
}

void AgentServer::ReadLines(Slot& slot, uint64 number) noexcept {
    String pending(allocator_);
    char buffer[AgentReadBytes];
    for (;;) {
        const platform::FileTransfer read = slot.connection.Read(buffer, sizeof(buffer));
        if (!read.status) {
            return;
        }

        usize begin = 0;
        for (usize index = 0; index < read.bytes; ++index) {
            if (buffer[index] != '\n') {
                continue;
            }

            if (!pending.TryAppend(StringView(buffer + begin, index - begin))) {
                return;
            }

            begin = index + 1;
            const StringView line = pending.View().TrimAscii();
            if (!line.IsEmpty() && !Queue(AgentEventKind::Message, number, line)) {
                return;
            }

            pending.Clear();
        }

        if (!pending.TryAppend(StringView(buffer + begin, read.bytes - begin))) {
            return;
        }

        if (pending.ByteCount() > MaxLineBytes) {
            Log::Warning(LogEditorAgent,
                         "Disconnected agent {Agent}: a message exceeds {Limit} bytes", number,
                         MaxLineBytes);
            return;
        }
    }
}

void AgentServer::Read(Slot& slot) noexcept {
    const uint64 number = slot.number; // 이 스레드가 도는 동안 바뀌지 않는다
    ReadLines(slot, number);
    {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        slot.phase = Phase::Closing;
        slot.connection.Shutdown();
        changed_.NotifyAll();
        while (slot.writerRunning) {
            static_cast<void>(changed_.Wait(mutex_));
        }
    }

    slot.connection.Close();
    // 끝내는 중이면 넣지 못하지만 그때는 꺼낼 쪽도 없다.
    static_cast<void>(Queue(AgentEventKind::Disconnected, number, {}));
    platform::LockGuard<platform::Mutex> lock(mutex_);
    slot.phase = Phase::Free;
}

void AgentServer::Write(Slot& slot) noexcept {
    String sending(allocator_);
    for (;;) {
        {
            platform::LockGuard<platform::Mutex> lock(mutex_);
            while (slot.phase == Phase::Active && slot.outgoing.IsEmpty()) {
                static_cast<void>(changed_.Wait(mutex_));
            }

            if (slot.phase != Phase::Active) {
                slot.writerRunning = false;
                changed_.NotifyAll();
                return;
            }

            sending = Move(slot.outgoing);
            slot.outgoing = String(allocator_);
        }

        const platform::FileTransfer written =
            slot.connection.Write(sending.View().Data(), sending.ByteCount());
        if (!written.status) {
            // 읽는 스레드가 깨어나 정리한다.
            platform::LockGuard<platform::Mutex> lock(mutex_);
            slot.connection.Shutdown();
        }
    }
}

} // namespace rocks::editor
