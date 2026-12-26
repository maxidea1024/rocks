#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/LocalChannel.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <SparksDebugLink/DebugLinkConnection.h>

// 게임 쪽 디버그 통로다(Docs/Design/SparksDebugger.ko.md 5.2절). 채널을 열고 adapter 하나를 받아
// 메시지를 게임 스레드의 큐로 옮긴다. 게임 스레드는 기다리지 않는다: 받은 것은 TryTake로 꺼내고
// 보낼 것은 Send로 쌓는다(쓰기 스레드가 보낸다).
//
// 사용 예:
//   DebugLinkServer server(allocator, receiver);
//   server.Open("MyGame", "Game");
//   DebugLinkEvent event(allocator);
//   while (server.TryTake(event)) {              // 게임 스레드, 프레임마다
//       if (event.kind == DebugLinkEventKind::Message) {
//           (void)server.Send(event.connection, Reply(event.message.View()));
//       }
//   }
//   server.Close();

namespace rocks::sparks {

enum class DebugLinkEventKind : uint8 {
    Connected,    // 인사가 끝났다
    Message,      // message가 요청 하나다
    Disconnected, // 상대가 끊었다
};

struct DebugLinkEvent {
    explicit DebugLinkEvent(Allocator& allocator) noexcept : message(allocator) {
    }

    DebugLinkEventKind kind = DebugLinkEventKind::Message;
    uint64 connection = 0; // 연결 번호(1부터 — Send에 돌려준다)
    String message;
};

// 받는 스레드가 부르는 쪽이다. 두 함수 모두 게임 스레드가 아닌 곳에서 불리고 오래 걸리면 안 된다.
class DebugLinkReceiver {
public:
    virtual ~DebugLinkReceiver() noexcept = default;

    // 큐에 넣기 전의 메시지다. true면 여기서 처리한 것이고 큐에 넣지 않는다(도는 실행에 바로 닿아야
    // 하는 pause).
    virtual bool OnReceived(StringView message) noexcept {
        static_cast<void>(message);
        return false;
    }

    // 큐에 새 것이 들어갔다(기다리는 게임 스레드를 깨운다).
    virtual void OnQueued() noexcept {
    }
};

class ROCKS_SPARKSDEBUGLINK_API DebugLinkServer final {
public:
    // 게임이 꺼내지 않은 요청의 상한이다. 차면 읽기를 멈춘다(요청을 버리지 않는다).
    static constexpr usize MaxQueuedEvents = 1'024;
    // 꺼내지 않은 요청의 byte 상한이다. 넘으면(메시지 하나는 언제나 받는다) 읽기를 멈춘다.
    static constexpr usize MaxQueuedRequestBytes = usize(16) << 20;
    // 상대가 읽지 않아 쌓인 답의 byte 상한이다. 넘으면 연결을 끊는다(답을 골라 버리면 상대가
    // 기다린다).
    static constexpr usize MaxQueuedAnswerBytes = usize(64) << 20;
    // Close가 쌓인 것을 마저 보내기를 기다리는 시간의 상한이다.
    static constexpr uint32 CloseFlushMilliseconds = 1'000;
    // 받은 뒤 이만큼 지나도 인사를 끝내지 않은 상대는 끊는다. 인사하는 동안 다음 상대는 기다린다.
    static constexpr uint32 GreetMilliseconds = 1'000;
    // 보내지 못한 로그의 상한이다. 넘으면 새 로그를 버리고 수를 센다.
    static constexpr usize MaxQueuedLogBytes = usize(4) << 20;

    // allocator는 여러 스레드에서 쓴다. receiver는 Close까지 살아 있어야 한다.
    DebugLinkServer(Allocator& allocator, DebugLinkReceiver& receiver) noexcept;
    ~DebugLinkServer() noexcept;
    DebugLinkServer(const DebugLinkServer&) = delete;
    DebugLinkServer& operator=(const DebugLinkServer&) = delete;

    // 채널을 열고 스레드를 시작한다. project와 kind는 인사에 싣는다(DebugLinkPeer). 실패: 이미
    // 열려 있으면 WrongContext, 이 프로세스의 다른 서버가 열었으면 AlreadyExists, 지원하지 않는
    // 플랫폼은 Unsupported, 스레드를 만들지 못하면 DependencyFailed.
    Result<void> Open(StringView project, StringView kind) noexcept;

    // 쌓인 것을 마저 보내고(상대가 읽지 않으면 CloseFlushMilliseconds까지만) 연결을 끊고 스레드를
    // 끝낸다. 꺼내지 않은 요청은 버린다. 여러 번 불러도 된다.
    void Close() noexcept;

    bool IsOpen() const noexcept {
        return listener_.IsOpen();
    }

    // 받은 것 하나를 꺼낸다(순서대로). 없으면 false다.
    bool TryTake(DebugLinkEvent& event) noexcept;

    // connection에 보낼 메시지를 쌓는다. 이미 끊긴 연결이면 버리고 성공이다. 실패: 상한을 넘는
    // 메시지는 InvalidArgument, 쌓인 답이 상한을 넘어 연결을 끊었으면 CapacityExceeded, 할당 실패는
    // OutOfMemory.
    Result<void> Send(uint64 connection, StringView message) noexcept;

    // Send와 같지만 쌓인 로그가 상한을 넘으면 버리고 false다(TakeDroppedLogs가 센다).
    bool SendLog(uint64 connection, StringView message) noexcept;

    // 지난번 뒤에 버린 로그 수다.
    uint64 TakeDroppedLogs() noexcept;

private:
    struct Outgoing {
        explicit Outgoing(Allocator& allocator) noexcept : message(allocator) {
        }

        String message;
        bool log = false;
    };

    // 연결 하나의 상태다. 한 연결을 두 스레드가 쓰므로 닫기 전에 쓰기 스레드가 손을 뗀다.
    enum class Phase : uint8 {
        Idle,   // 연결 없음(받을 수 있다)
        Active, // 읽는 스레드가 맡았다
        Closing // 끊는 중: 새 쓰기를 시작하지 않는다
    };

    static void AcceptThread(void* server) noexcept;
    static void ReadThread(void* server) noexcept;
    static void WriteThread(void* server) noexcept;
    void Accept() noexcept;
    void Read() noexcept;
    void Write() noexcept;
    // 쓸 것이 생기거나 연결의 상태가 바뀔 때까지 기다린다. 인사가 늦은 연결은 끊는다. mutex_를 잡고
    // 부른다.
    void WaitToWrite() noexcept ROCKS_REQUIRES(mutex_);
    // 앞 연결이 떠나거나 자리를 잡을 때까지 기다린다. 서버를 닫는 중이면 false다. mutex_를 잡고
    // 부른다.
    bool WaitForRoom() noexcept ROCKS_REQUIRES(mutex_);
    // 첫 메시지를 확인하고 답한다. 붙이기로 했으면 true다(묻기만 한 상대는 답하고 false다).
    bool Greet() noexcept;
    // 큐 끝에 넣는다. 차 있으면 기다린다. 서버를 닫는 중이면 false다.
    bool Queue(DebugLinkEventKind kind, uint64 connection, String&& message) noexcept;
    Result<void> Push(uint64 connection, StringView message, bool log, bool& dropped) noexcept;

    Allocator& allocator_;
    DebugLinkReceiver& receiver_;
    platform::LocalListener listener_;
    DebugLinkConnection connection_;
    String project_;
    String kind_;
    platform::Thread acceptThread_;
    platform::Thread readThread_;
    platform::Thread writeThread_;

    platform::Mutex mutex_;
    platform::ConditionVariable changed_; // phase·stopping·outgoing·incoming이 바뀌었다
    Phase phase_ = Phase::Idle;
    bool stopping_ = false;
    bool greeted_ = false; // 인사가 끝났다: Send가 받고 다른 상대를 거절한다
    bool writing_ = false; // 쓰기 스레드가 connection_을 쓰는 중이다
    uint64 connectionNumber_ = 0;
    uint64 acceptedAt_ = 0; // 지금 연결을 받은 때(단조 시계 ns)
    Array<DebugLinkEvent> incoming_;
    usize incomingHead_ = 0;
    usize incomingBytes_ = 0;
    // 끊긴 연결의 번호다(0이면 없음). 큐가 아니라 따로 두어 할당 실패로 잃지 않는다. 게임 스레드가
    // 꺼낼 때까지 다음 연결을 받지 않는다.
    uint64 disconnected_ = 0;
    Array<Outgoing> outgoing_;
    usize outgoingHead_ = 0;
    usize logBytes_ = 0;
    usize answerBytes_ = 0;
    uint64 droppedLogs_ = 0;
};

} // namespace rocks::sparks
