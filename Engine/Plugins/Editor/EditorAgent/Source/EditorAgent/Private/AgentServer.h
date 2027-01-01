#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/LocalChannel.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>

namespace rocks::editor {

// 에이전트가 붙는 로컬 채널의 접두다. RocksAgent 프로그램이 같은 값을 쓴다
// (Programs/RocksAgent/Private/Main.cpp).
inline constexpr StringView AgentChannelPrefix = "rocks-agent";

enum class AgentEventKind : uint8 {
    Message,     // message가 받은 한 줄이다
    Disconnected // 상대가 끊었다. 그 연결의 Message를 모두 꺼낸 뒤에 온다
};

struct AgentEvent {
    explicit AgentEvent(Allocator& allocator) noexcept : message(allocator) {
    }

    AgentEventKind kind = AgentEventKind::Message;
    uint64 connection = 0; // 연결 번호(1부터 — Send에 돌려준다)
    String message;
};

// 에이전트 여러 개를 받는 줄 단위 서버다(Docs/Design/EditorAgent). 같은 사용자의 프로세스만 붙을 수
// 있는 로컬 채널을 쓰고 네트워크로는 열리지 않는다. 메시지 하나가 '\n'으로 끝나는 UTF-8 한 줄이다.
//
// 받기와 쓰기는 연결마다 전용 스레드가 맡는다. 게임 스레드는 TryTake·Send로 큐만 만지므로 상대가
// 느려도 멈추지 않는다.
//
// 사용 예:
//   AgentServer server(allocator, &platform::WakeMessageWait);
//   if (auto opened = server.Open(); !opened) { ... }
//   AgentEvent event(allocator);
//   while (server.TryTake(event)) {
//       if (event.kind == AgentEventKind::Message) { (void)server.Send(event.connection, answer); }
//   }
//   server.Close();
//
// 스레드: 공개 함수는 소유 스레드(게임 스레드)에서만 부른다. queued는 받는 스레드에서 불린다.
class AgentServer final {
public:
    // 동시에 붙을 수 있는 수다. 대화 창의 프로그램 여섯과 밖에서 붙은 에이전트 넷이다
    // (AgentChatToolHost::MaxOutsideConnections). 넘친 연결은 바로 닫는다.
    static constexpr usize MaxConnections = 10;
    // 한 줄의 상한이다. 넘으면 그 연결을 끊는다.
    static constexpr usize MaxLineBytes = usize(4) << 20;
    // 게임 스레드가 아직 꺼내지 않은 메시지 수의 상한이다. 차면 받는 스레드가 기다린다.
    static constexpr usize MaxQueuedEvents = 256;
    // 연결 하나가 아직 읽어 가지 않은 답의 상한이다. 넘으면 그 연결을 끊는다.
    static constexpr usize MaxQueuedAnswerBytes = usize(16) << 20;

    // queued는 새 사건이 큐에 들어갈 때마다 부른다(잠든 셸 루프를 깨운다). 비우면 부르지 않는다.
    AgentServer(Allocator& allocator, void (*queued)() noexcept) noexcept;
    ~AgentServer() noexcept;
    AgentServer(const AgentServer&) = delete;
    AgentServer& operator=(const AgentServer&) = delete;

    // 채널을 열고 받기 시작한다. 이미 열려 있으면 WrongContext, 스레드를 만들지 못하면
    // DependencyFailed, 그 밖은 채널의 오류다.
    Result<void> Open() noexcept;
    // 모든 연결을 끊고 스레드를 거둔다. 열리지 않았으면 아무것도 하지 않는다.
    void Close() noexcept;

    bool IsOpen() const noexcept {
        return listener_.IsOpen();
    }

    // 사건 하나를 꺼낸다. 없으면 거짓이다.
    bool TryTake(AgentEvent& event) noexcept;
    // 꺼내지 않은 사건이 있는지다.
    bool HasEvents() const noexcept;
    // connection에 한 줄을 보낸다('\n'은 여기서 붙인다). 이미 끊긴 연결이면 버리고 성공이다. 답이
    // 너무 밀렸으면 연결을 끊고 CapacityExceeded, 할당 실패는 OutOfMemory다.
    Result<void> Send(uint64 connection, StringView line) noexcept;
    // connection을 끊는다. 이미 끊겼으면 아무 일도 없다. Disconnected는 그대로 온다.
    void Disconnect(uint64 connection) noexcept;

private:
    enum class Phase : uint8 {
        Free,   // 연결 없음(받을 수 있다)
        Active, // 읽는 스레드가 맡았다
        Closing // 끊는 중: 새 쓰기를 시작하지 않는다
    };

    struct Slot {
        AgentServer* server = nullptr;
        platform::LocalConnection connection;
        platform::Thread reader;
        platform::Thread writer;
        Phase phase = Phase::Free;
        bool writerRunning = false;
        uint64 number = 0;
        String outgoing;

        explicit Slot(Allocator& allocator) noexcept : outgoing(allocator) {
        }
    };

    static void AcceptThread(void* server) noexcept;
    static void ReadThread(void* slot) noexcept;
    static void WriteThread(void* slot) noexcept;
    void Accept() noexcept;
    void Read(Slot& slot) noexcept;
    void ReadLines(Slot& slot, uint64 number) noexcept;
    void Write(Slot& slot) noexcept;
    bool StartSlot(Slot& slot, platform::LocalConnection&& connection) noexcept;
    Slot* FindFreeSlot() noexcept;
    bool Queue(AgentEventKind kind, uint64 connection, StringView message) noexcept;
    static void JoinSlot(Slot& slot) noexcept;

    Allocator& allocator_;
    void (*queued_)() noexcept;
    platform::LocalListener listener_;
    platform::Thread acceptThread_;
    Slot slots_[MaxConnections];

    mutable platform::Mutex mutex_;
    platform::ConditionVariable changed_; // phase·stopping·outgoing·incoming이 바뀌었다
    bool stopping_ = false;
    uint64 lastNumber_ = 0;
    Array<AgentEvent> incoming_;
};

} // namespace rocks::editor
