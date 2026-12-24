#include <SparksDebugLink/DebugLinkServer.h>

#include <Core/FileError.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Clock.h>
#include "DebugLinkGreeting.h"

namespace rocks::sparks {

namespace {

constexpr uint64 NanosecondsPerMillisecond = 1'000'000;

// 큐의 앞을 비운 자리가 이만큼 쌓이면 당긴다.
constexpr usize CompactAt = 64;

// 배열 앞의 head개를 버린 것으로 치는 큐에서 하나를 꺼낸다.
template <class T>
T TakeFront(Array<T>& items, usize& head) noexcept {
    T item = Move(items[head]);
    ++head;
    if (head == items.Size()) {
        items.Clear();
        head = 0;
    } else if (head >= CompactAt && head * 2 >= items.Size()) {
        // 앞에서 지우기는 할당하지 않고 범위도 맞으므로 실패하지 않는다.
        static_cast<void>(items.TryRemoveAt(0, head));
        head = 0;
    }

    return item;
}

} // namespace

DebugLinkServer::DebugLinkServer(Allocator& allocator, DebugLinkReceiver& receiver) noexcept
    : allocator_(allocator), receiver_(receiver), project_(allocator), kind_(allocator),
      incoming_(allocator), outgoing_(allocator) {
}

DebugLinkServer::~DebugLinkServer() noexcept {
    Close();
}

Result<void> DebugLinkServer::Open(StringView project, StringView kind) noexcept {
    if (listener_.IsOpen()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (auto assigned = project_.TryAssign(project); !assigned) {
        return assigned;
    }

    if (auto assigned = kind_.TryAssign(kind); !assigned) {
        return assigned;
    }

    const platform::FileStatus opened =
        listener_.Open(DebugLinkPrefix.Data(), DebugLinkPrefix.ByteCount());
    if (opened.code != platform::FileCode::Success) {
        return Result<void>::Failure(FileErrorCode(opened));
    }

    stopping_ = false;
    platform::ThreadOptions options;
    options.name = "SparksDebugAccept";
    bool started =
        acceptThread_.Start(&AcceptThread, this, options) == platform::ThreadStatus::Success;
    options.name = "SparksDebugRead";
    started =
        started && readThread_.Start(&ReadThread, this, options) == platform::ThreadStatus::Success;
    options.name = "SparksDebugWrite";
    started = started &&
              writeThread_.Start(&WriteThread, this, options) == platform::ThreadStatus::Success;
    if (!started) {
        Close();
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    return Result<void>::Success();
}

void DebugLinkServer::Close() noexcept {
    if (!listener_.IsOpen()) {
        return;
    }

    {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        // 게임이 끝났다는 알림까지는 보낸다. 상대가 읽지 않으면 기다리지 않고 끊는다.
        const uint64 begin = platform::MonotonicNanoseconds();
        while (greeted_ && (writing_ || !outgoing_.IsEmpty())) {
            const uint64 waited =
                (platform::MonotonicNanoseconds() - begin) / NanosecondsPerMillisecond;
            if (waited >= CloseFlushMilliseconds) {
                break;
            }

            static_cast<void>(
                changed_.Wait(mutex_, CloseFlushMilliseconds - static_cast<uint32>(waited)));
        }

        stopping_ = true;
        // 읽는 스레드가 맡은 연결만 깨운다. 닫는 일은 그 스레드가 한다.
        if (phase_ == Phase::Active) {
            connection_.Shutdown();
        }

        changed_.NotifyAll();
    }

    listener_.Shutdown();
    platform::Thread* const threads[] = {&acceptThread_, &readThread_, &writeThread_};
    for (platform::Thread* thread : threads) {
        if (thread->IsJoinable()) {
            static_cast<void>(thread->Join());
        }
    }

    connection_.Close();
    listener_.Close();
    phase_ = Phase::Idle;
    greeted_ = false;
    incoming_.Clear();
    incomingHead_ = 0;
    incomingBytes_ = 0;
    disconnected_ = 0;
    outgoing_.Clear();
    outgoingHead_ = 0;
    logBytes_ = 0;
    answerBytes_ = 0;
    droppedLogs_ = 0;
}

bool DebugLinkServer::TryTake(DebugLinkEvent& event) noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    if (incoming_.IsEmpty()) {
        // 그 연결의 요청을 모두 꺼낸 뒤다.
        if (disconnected_ == 0) {
            return false;
        }

        event.kind = DebugLinkEventKind::Disconnected;
        event.connection = disconnected_;
        event.message.Clear();
        disconnected_ = 0;
        changed_.NotifyAll();
        return true;
    }

    event = TakeFront(incoming_, incomingHead_);
    incomingBytes_ -= event.message.ByteCount();
    // 읽는 스레드가 자리를 기다릴 수 있다.
    changed_.NotifyAll();
    return true;
}

Result<void> DebugLinkServer::Push(uint64 connection, StringView message, bool log,
                                   bool& dropped) noexcept {
    dropped = false;
    if (message.ByteCount() > MaxDebugMessageBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::LockGuard<platform::Mutex> lock(mutex_);
    if (!greeted_ || connection != connectionNumber_) {
        return Result<void>::Success();
    }

    if (log && logBytes_ + message.ByteCount() > MaxQueuedLogBytes) {
        ++droppedLogs_;
        dropped = true;
        return Result<void>::Success();
    }

    if (!log && answerBytes_ + message.ByteCount() > MaxQueuedAnswerBytes) {
        connection_.Shutdown();
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Outgoing item(allocator_);
    item.log = log;
    if (auto assigned = item.message.TryAssign(message); !assigned) {
        return assigned;
    }

    if (auto pushed = outgoing_.TryPushBack(Move(item)); !pushed) {
        return pushed;
    }

    (log ? logBytes_ : answerBytes_) += message.ByteCount();
    changed_.NotifyAll();
    return Result<void>::Success();
}

Result<void> DebugLinkServer::Send(uint64 connection, StringView message) noexcept {
    bool dropped = false;
    return Push(connection, message, false, dropped);
}

bool DebugLinkServer::SendLog(uint64 connection, StringView message) noexcept {
    bool dropped = false;
    if (!Push(connection, message, true, dropped)) {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        ++droppedLogs_;
        return false;
    }

    return !dropped;
}

uint64 DebugLinkServer::TakeDroppedLogs() noexcept {
    platform::LockGuard<platform::Mutex> lock(mutex_);
    const uint64 dropped = droppedLogs_;
    droppedLogs_ = 0;
    return dropped;
}

void DebugLinkServer::AcceptThread(void* server) noexcept {
    static_cast<DebugLinkServer*>(server)->Accept();
}

void DebugLinkServer::ReadThread(void* server) noexcept {
    static_cast<DebugLinkServer*>(server)->Read();
}

void DebugLinkServer::WriteThread(void* server) noexcept {
    static_cast<DebugLinkServer*>(server)->Write();
}

bool DebugLinkServer::WaitForRoom() noexcept {
    // 닫는 중인 연결은 금방 끝난다(막힌 호출을 이미 깨웠다). 인사 중인 연결은 묻기만 하고 떠날 수
    // 있으므로 거절하기 전에 기다린다. 말없는 연결은 쓰는 스레드가 끊는다.
    while (!stopping_ && (phase_ == Phase::Closing || (phase_ == Phase::Active && !greeted_))) {
        static_cast<void>(changed_.Wait(mutex_));
    }

    return !stopping_;
}

void DebugLinkServer::Accept() noexcept {
    for (;;) {
        DebugLinkConnection next;
        const platform::FileStatus accepted = listener_.Accept(next.channel_);
        if (accepted.code == platform::FileCode::NotOpen) {
            return;
        }

        if (accepted.code != platform::FileCode::Success) {
            // 붙다 만 상대다. 같은 실패가 이어져도 CPU를 쓰지 않게 잠깐 쉰다.
            platform::LockGuard<platform::Mutex> lock(mutex_);
            if (!stopping_) {
                static_cast<void>(changed_.Wait(mutex_, 100));
            }

            continue;
        }

        bool taken = false;
        {
            platform::LockGuard<platform::Mutex> lock(mutex_);
            if (!WaitForRoom()) {
                return;
            }

            if (phase_ == Phase::Idle) {
                connection_.channel_ = Move(next.channel_);
                phase_ = Phase::Active;
                ++connectionNumber_;
                acceptedAt_ = platform::MonotonicNanoseconds();
                taken = true;
                changed_.NotifyAll();
            }
        }

        if (!taken) {
            // 이미 디버거가 붙어 있다. 까닭은 OS 버퍼에 들어가는 크기라 기다리지 않는다.
            StringBuilder<256> refusal(allocator_);
            const DebugLinkGreeting greeting{project_.View(), kind_.View(),
                                             "Another debugger is already attached"};
            if (WriteGreeting(refusal, greeting)) {
                static_cast<void>(next.Write(refusal.View()));
            }
        }
    }
}

bool DebugLinkServer::Greet() noexcept {
    String hello(allocator_);
    auto read = connection_.Read(hello);
    if (!read || !read.Value()) {
        return false;
    }

    DebugLinkPeer peer(allocator_);
    bool query = false;
    if (!ReadGreeting(hello.View(), peer, query)) {
        return false;
    }

    DebugLinkGreeting greeting{project_.View(), kind_.View(), {}};
    StringBuilder<512> answer(allocator_);
    if (query || peer.version == DebugLinkVersion) {
        const bool written =
            WriteGreeting(answer, greeting) && connection_.Write(answer.View());
        return written && !query;
    }

    StringBuilder<256> reason(allocator_);
    reason.AppendFormat("The game speaks debug protocol {} and the debugger speaks {}; build both "
                        "from the same engine version",
                        DebugLinkVersion, peer.version);
    greeting.error = reason.View();
    if (!reason.HasFailed() && WriteGreeting(answer, greeting)) {
        static_cast<void>(connection_.Write(answer.View()));
    }

    return false;
}

bool DebugLinkServer::Queue(DebugLinkEventKind kind, uint64 connection, String&& message) noexcept {
    DebugLinkEvent event(allocator_);
    event.kind = kind;
    event.connection = connection;
    event.message = Move(message);
    {
        platform::LockGuard<platform::Mutex> lock(mutex_);
        const usize bytes = event.message.ByteCount();
        const auto full = [&] {
            return incoming_.Size() - incomingHead_ >= MaxQueuedEvents ||
                   (incomingBytes_ != 0 && incomingBytes_ + bytes > MaxQueuedRequestBytes);
        };
        while (!stopping_ && full()) {
            static_cast<void>(changed_.Wait(mutex_));
        }

        if (stopping_ || !incoming_.TryPushBack(Move(event))) {
            return false;
        }

        incomingBytes_ += bytes;
    }

    receiver_.OnQueued();
    return true;
}

void DebugLinkServer::Read() noexcept {
    for (;;) {
        uint64 number = 0;
        {
            platform::LockGuard<platform::Mutex> lock(mutex_);
            while (!stopping_ && phase_ != Phase::Active) {
                static_cast<void>(changed_.Wait(mutex_));
            }

            if (phase_ != Phase::Active) {
                return;
            }

            number = connectionNumber_;
        }

        bool connected = false; // 게임 스레드가 Connected를 받는다(끊긴 것도 알려야 한다)
        if (Greet()) {
            {
                // 게임 스레드는 Connected를 꺼내자마자 보낼 수 있다.
                platform::LockGuard<platform::Mutex> lock(mutex_);
                greeted_ = true;
                changed_.NotifyAll();
            }

            connected = Queue(DebugLinkEventKind::Connected, number, String(allocator_));
            while (connected) {
                String message(allocator_);
                auto read = connection_.Read(message);
                if (!read || !read.Value()) {
                    break;
                }

                if (!receiver_.OnReceived(message.View()) &&
                    !Queue(DebugLinkEventKind::Message, number, Move(message))) {
                    break;
                }
            }
        }

        {
            platform::LockGuard<platform::Mutex> lock(mutex_);
            phase_ = Phase::Closing;
            greeted_ = false;
            connection_.Shutdown();
            outgoing_.Clear();
            outgoingHead_ = 0;
            logBytes_ = 0;
            answerBytes_ = 0;
            droppedLogs_ = 0; // 다음 상대의 것이 아니다
            while (writing_) {
                static_cast<void>(changed_.Wait(mutex_));
            }
        }

        // 쓰는 스레드가 손을 뗐고 phase가 Closing이라 다시 잡지 않는다.
        connection_.Close();
        if (connected) {
            {
                platform::LockGuard<platform::Mutex> lock(mutex_);
                disconnected_ = number;
            }

            receiver_.OnQueued();
        }

        platform::LockGuard<platform::Mutex> lock(mutex_);
        while (!stopping_ && disconnected_ != 0) {
            static_cast<void>(changed_.Wait(mutex_));
        }

        phase_ = Phase::Idle;
        changed_.NotifyAll();
        if (stopping_) {
            return;
        }
    }
}

void DebugLinkServer::WaitToWrite() noexcept {
    if (phase_ == Phase::Active && !greeted_) {
        const uint64 waited =
            (platform::MonotonicNanoseconds() - acceptedAt_) / NanosecondsPerMillisecond;
        if (waited < GreetMilliseconds) {
            static_cast<void>(
                changed_.Wait(mutex_, GreetMilliseconds - static_cast<uint32>(waited)));
            return;
        }

        // 읽는 스레드가 깨어나 닫고 알린다.
        connection_.Shutdown();
    }

    static_cast<void>(changed_.Wait(mutex_));
}

void DebugLinkServer::Write() noexcept {
    for (;;) {
        Outgoing item(allocator_);
        {
            platform::LockGuard<platform::Mutex> lock(mutex_);
            while (!stopping_ && (!greeted_ || outgoing_.IsEmpty())) {
                WaitToWrite();
            }

            if (stopping_) {
                return;
            }

            item = TakeFront(outgoing_, outgoingHead_);
            (item.log ? logBytes_ : answerBytes_) -= item.message.ByteCount();
            writing_ = true;
        }

        const auto written = connection_.Write(item.message.View());
        platform::LockGuard<platform::Mutex> lock(mutex_);
        if (!written) {
            // 읽는 스레드가 끊긴 것을 보고 정리한다.
            connection_.Shutdown();
        }

        writing_ = false;
        changed_.NotifyAll();
    }
}

} // namespace rocks::sparks
