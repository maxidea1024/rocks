#pragma once

#include <Platform/Sync/WaitTypes.h>

#include <Platform/File.h>

// 같은 컴퓨터의 두 프로세스를 잇는 양방향 byte 통로다(Docs/Design/SparksDebugger.ko.md 5.1절).
// Windows는 named pipe, macOS는 Unix domain socket이다. 네트워크로 열리지 않고, 연 사용자만 붙을 수
// 있다. 채널은 접두 이름과 연 프로세스의 ID로 구별한다.
//
// 사용 예(여는 쪽 — 전용 스레드):
//   platform::LocalListener listener;
//   if (auto opened = listener.Open("rocks-sparks", 12); !opened) { ... }
//   platform::LocalConnection connection;
//   while (listener.Accept(connection)) { // listener.Shutdown()이 끝낸다
//       char buffer[4096];
//       for (;;) {
//           const auto read = connection.Read(buffer, sizeof(buffer));
//           if (!read.status) { break; }   // EndOfFile이면 상대가 닫았다
//           (void)connection.Write(buffer, read.bytes);
//       }
//       connection.Close();
//   }
//   // 다른 스레드가 끝낼 때: listener.Shutdown() 뒤 Join한다. 막힌 Read까지 깨우려면 종료 표시와
//   // connection을 mutex로 지킨다: Accept 뒤와 Close를 잠금 안에서 하고(표시가 서 있으면 바로
//   // 닫는다), 끝내는 쪽은 잠금 안에서 표시를 세우고 connection.Shutdown()을 부른다
//   // (SparksDebugLink의 DebugLinkServer가 그 예다).
//
// 사용 예(붙는 쪽):
//   uint32 processes[64];
//   usize count = 0;
//   if (platform::EnumerateLocalChannels("rocks-sparks", 12, processes, 64, count) && count != 0) {
//       platform::LocalConnection connection;
//       if (connection.Connect("rocks-sparks", 12, processes[0], 5'000)) { ... }
//   }
//
// 접두: 1~32글자이고 영문자·숫자·'-'·'_'만 쓴다. 어기면 InvalidArgument다.
// Android·iOS는 지원하지 않는다(Open·Connect·EnumerateLocalChannels가 Unsupported).
namespace rocks::platform {

// 채널 접두의 최대 byte 수다.
inline constexpr usize MaxLocalChannelPrefixBytes = 32;

// 연결된 통로의 한쪽이다.
//
// 스레드: Read 하나와 Write 하나는 서로 다른 스레드에서 동시에 불러도 된다. Shutdown은 그 도중에
// 다른 스레드에서 불러도 된다. Connect·Close·이동·소멸과 이 객체를 채우는 Accept는 다른 호출과
// 겹치면 안 된다(Shutdown으로 깨우고 스레드가 돌아온 뒤에 부른다).
class ROCKS_PLATFORMBASE_API LocalConnection final {
public:
    LocalConnection() noexcept = default;
    ~LocalConnection() noexcept;
    LocalConnection(LocalConnection&& other) noexcept;
    LocalConnection& operator=(LocalConnection&& other) noexcept;
    LocalConnection(const LocalConnection&) = delete;
    LocalConnection& operator=(const LocalConnection&) = delete;

    // processId 프로세스가 prefix로 연 채널에 붙는다. 상대의 Accept를 기다리지 않는다(먼저 쓴
    // byte는 Accept 뒤에 읽힌다). 붙을 자리가 없으면 최대 timeoutMilliseconds 기다린다. 실패는
    // 다음과 같다.
    // - AlreadyOpen: 이미 연결되어 있다.
    // - NotFound: 그 채널이 없다(연 프로세스가 끝난 경우를 포함한다).
    // - NoProgress: 시간 안에 자리가 나지 않았다.
    // - AccessDenied: 다른 사용자가 연 채널이다.
    // - InvalidArgument, Unsupported, OutOfMemory, 그 밖은 OS 원인 코드다.
    FileStatus Connect(const char* prefix, usize prefixBytes, uint32 processId,
                       uint32 timeoutMilliseconds) noexcept;

    bool IsOpen() const noexcept {
        return state_ != nullptr;
    }

    // 최대 capacity byte를 읽는다. 데이터가 올 때까지 기다리며 데이터가 있으면 Success와 1 byte
    // 이상이다. 상대가 닫았고 남은 데이터가 없으면 EndOfFile과 0이다. 연결이 없거나 이쪽에서
    // Shutdown했으면 NotOpen이다. buffer가 null이거나 capacity가 0이면 InvalidArgument다.
    FileTransfer Read(void* buffer, usize capacity) noexcept;

    // data를 모두 쓴다. 상대가 읽지 않아 OS 버퍼가 차면 기다린다. bytes는 쓴 byte 수다. 상대가
    // 닫았으면 EndOfFile, 연결이 없거나 이쪽에서 Shutdown했으면 NotOpen이다. bytes가 0이면 아무것도
    // 하지 않고 Success다.
    FileTransfer Write(const void* data, usize bytes) noexcept;

    // 진행 중인 Read·Write를 깨우고 이후의 Read·Write가 바로 NotOpen으로 끝나게 한다. handle은
    // Close까지 남는다. 상대는 Close한 뒤에야 끝을 본다고 여긴다(플랫폼에 따라 더 일찍 볼 수 있다).
    // 여러 번 불러도 되고 연결이 없으면 아무 일도 하지 않는다.
    void Shutdown() noexcept;

    // 연결을 닫는다. 이미 쓴 byte는 상대가 끝까지 읽을 수 있다. 여러 번 불러도 된다.
    void Close() noexcept;

    // 플랫폼 구현만 정의하는 상태다. 공개 API가 아니다.
    struct State;

private:
    friend class LocalListener;

    State* state_ = nullptr;
};

// 이 프로세스의 채널을 열고 연결을 받는다.
//
// 스레드: Accept는 한 스레드에서 부른다. Shutdown은 그 도중에 다른 스레드에서 불러도 된다.
// Open·Close·소멸은 다른 호출과 겹치면 안 된다.
class ROCKS_PLATFORMBASE_API LocalListener final {
public:
    LocalListener() noexcept = default;
    ~LocalListener() noexcept;
    LocalListener(const LocalListener&) = delete;
    LocalListener& operator=(const LocalListener&) = delete;

    // prefix와 현재 프로세스 ID로 채널을 연다. 성공한 순간부터 다른 프로세스가 목록에서 보고 붙을
    // 수 있다. 이미 열었으면 AlreadyOpen, 이 프로세스가 같은 접두를 다른 객체로 열어 두었으면
    // AlreadyExists다. 그 밖은 InvalidArgument, Unsupported, OutOfMemory, OS 원인 코드다.
    FileStatus Open(const char* prefix, usize prefixBytes) noexcept;

    bool IsOpen() const noexcept {
        return state_ != nullptr;
    }

    // 연결 하나를 기다려 connection에 둔다. connection이 이미 열려 있으면 AlreadyOpen이다. 채널이
    // 닫혀 있거나 Shutdown했으면 NotOpen이다. 그 밖의 실패 뒤에는 다시 불러도 된다.
    FileStatus Accept(LocalConnection& connection) noexcept;

    // 진행 중인 Accept를 깨우고 이후의 Accept가 바로 NotOpen으로 끝나게 한다. 여러 번 불러도 된다.
    void Shutdown() noexcept;

    // 채널을 닫는다. 이미 받은 연결은 남는다. 여러 번 불러도 된다. Windows에서는 받은 연결이 모두
    // 닫힐 때까지 이름이 목록에 남는다(그동안 Connect는 NoProgress다).
    void Close() noexcept;

    // 플랫폼 구현만 정의하는 상태다. 공개 API가 아니다.
    struct State;

private:
    State* state_ = nullptr;
};

// prefix로 채널을 열어 둔 프로세스의 ID를 processIds에 쓰고 수를 count에 둔다(순서는 정하지
// 않는다). capacity가 모자라면 Overflow이며 count는 전체 수이고 앞의 capacity개만 쓴다. 끝난
// 프로세스가 남긴 이름은 정리하고 뺀다. Windows에서는 다른 사용자의 채널도 보일 수 있다(Connect가
// AccessDenied다). processIds가 null인데 capacity가 0이 아니면 InvalidArgument다.
ROCKS_PLATFORMBASE_API FileStatus EnumerateLocalChannels(const char* prefix, usize prefixBytes,
                                                         uint32* processIds, usize capacity,
                                                         usize& count) noexcept;

} // namespace rocks::platform
