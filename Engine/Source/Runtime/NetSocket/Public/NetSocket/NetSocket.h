#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NetBase/NetAddress.h>
#include <NetBase/NetStatBlock.h>

namespace rocks::net {

class NetConditionSimulator;
class NetMemoryNetwork;

// 소켓 버퍼의 기본 크기다. 서버는 여러 연결의 한 tick 치가 한꺼번에 몰린다.
inline constexpr uint32 NetClientSocketBufferBytes = 512U << 10;
inline constexpr uint32 NetServerSocketBufferBytes = 4U << 20;

struct NetSocketDesc {
    // 빈 주소(기본)면 IPv6·IPv4를 함께 받는 소켓을 모든 망에 열고, IPv6이 꺼진 환경에서는 IPv4
    // 소켓을 연다. IPv4나 IPv6 주소를 주면 그 체계만 쓰는 소켓이다.
    NetAddress bindAddress;
    // bindAddress가 비었을 때의 포트다. 0이면 OS가 고른다. 메모리 소켓에서는 노드 번호이며 0이면
    // 차례로 매긴다.
    uint16 port = 0;
    // OS에 요청하는 크기다. OS가 더 작게 줄 수 있고 그때는 경고를 남긴다. 0이면 OS 기본값이다.
    uint32 receiveBufferBytes = NetClientSocketBufferBytes;
    uint32 sendBufferBytes = NetClientSocketBufferBytes;
    // 같은 포트를 여러 소켓이 나눠 받는다(SO_REUSEPORT). Linux·Android만 되고 그 밖은
    // Unsupported다.
    bool reusePort = false;
    // broadcast 주소로 보낼 수 있다.
    bool allowBroadcast = false;
    // 있으면 이 IPv6 multicast 그룹으로 온 것도 받는다. 소켓을 여는 때 켜져 있는 망마다 든다. 들지
    // 못한 망은 로그에 남기고 넘어간다. IPv4 소켓과 메모리 소켓에서는 쓰이지 않는다.
    NetAddress multicastGroup;
    // 있으면 OS 소켓 대신 이 망에 연다. 소켓보다 오래 살아야 한다.
    NetMemoryNetwork* memoryNetwork = nullptr;
};

// 받을 자리 하나다. 호출자가 buffer를 채워 넘기고 나머지는 TryReceive가 쓴다. TryReceive는 자리끼리
// buffer를 바꿀 수 있다(버린 datagram의 자리를 메울 때). 그래서 받은 뒤에는 slot의 buffer로 읽는다.
struct NetReceiveSlot {
    Span<uint8> buffer;
    NetAddress address;
    uint32 byteCount = 0;
    // 받은 시각이다(NetSocket::NowNs의 시간축).
    uint64 receiveTimeNs = 0;
};

struct NetSendDatagram {
    NetAddress address;
    Span<const uint8> bytes;
};

// 한 번 받은 결과다.
struct NetReceived {
    // slots의 앞에서부터 채운 수다.
    uint32 count = 0;
    // 부르기 앞에 도착한 것을 모두 돌려주고 소켓이 빈 것을 보았는지다. 거짓이면 다시 부른다.
    // count가 0이어도 거짓일 수 있다: 너무 긴 datagram이나 시뮬레이터가 버린 것만 이어졌다.
    bool isDrained = false;
};

enum class NetWaitOutcome : uint8 {
    // 받을 것이 있거나 시뮬레이터가 내보낼 것이 있다. 이어서 TryReceive를 부른다. 드물게 받을 것이
    // 없을 수도 있다.
    Readable,
    // 제한 시간이 지났다. 가상 시각이 바뀌면 더 일찍 돌아온다.
    TimedOut,
    // Wake를 불렀다.
    Woken,
};

// UDP 소켓 하나다(Docs/Design/GameNetworking 3.1절). 기다리지 않는 송수신, 수신 lane이 쓰는 대기,
// 조건 시뮬레이터를 한데 둔다. OS 소켓이든 메모리 망이든 쓰는 법이 같다.
//
// 사용 예:
//   NetSocketDesc desc;
//   desc.port = 7777;
//   desc.receiveBufferBytes = NetServerSocketBufferBytes;
//   auto socket = NetSocket::TryOpen(desc);
//   if (!socket) { return Result<void>::Failure(socket.Error()); }
//   // 수신 lane
//   while (running) {
//       if (auto waited = socket.Value().TryWaitReadable(100); !waited) { break; }
//       for (;;) {
//           auto received = socket.Value().TryReceive(slots, laneStats);
//           if (!received) { break; }
//           Handle(slots.Left(received.Value().count));
//           if (received.Value().isDrained) { break; }
//       }
//   }
//
// 스레드: 받는 것과 보내는 것은 동시에 해도 되고, 각각은 한 번에 한 스레드만 한다. 통계 블록은
// 스레드마다 따로 넘긴다. Wake는 아무 스레드에서나 부른다. TryRebind와 소멸은 다른 호출이 없을 때
// 한다. 이동할 수 있다. 옮겨 나간 소켓은 없애거나 새로 대입하는 것만 된다.
class ROCKS_NETSOCKET_API NetSocket {
public:
    // 오류: 주소가 쓰이고 있으면 AlreadyExists, 권한이 없으면 PermissionDenied, 지원하지 않는
    // 옵션이면 Unsupported, 메모리 부족은 OutOfMemory, bindAddress가 IP가 아니면 InvalidArgument,
    // 그 밖의 OS 오류는 IoError(내용은 로그).
    static Result<NetSocket> TryOpen(const NetSocketDesc& desc) noexcept;

    NetSocket(NetSocket&& other) noexcept;
    NetSocket& operator=(NetSocket&& other) noexcept;
    ~NetSocket() noexcept;

    // 도착한 datagram을 slots의 앞에서부터 채운다. 기다리지 않는다. isDrained가 참일 때까지 다시
    // 부른다. buffer보다 긴 datagram과 상대 쪽 오류(ICMP)는 건너뛴다. slots가 비었으면 읽지 않고
    // 시뮬레이터가 붙잡은 송신만 내보낸다. 오류는 소켓을 더 쓸 수 없을 때(IoError)뿐이다.
    Result<NetReceived> TryReceive(Span<NetReceiveSlot> slots, NetStatBlock& stats) noexcept;

    // 앞에서부터 보내고 처리한 개수를 돌려준다. 송신 버퍼가 차면 거기서 멈춘다 — 나머지를 나중에
    // 다시 넘긴다. 한 datagram만의 실패는 세고 넘어가며 처리한 개수에 든다. 오류는 TryReceive와
    // 같다.
    Result<uint32> TrySend(Span<const NetSendDatagram> datagrams, NetStatBlock& stats) noexcept;

    // 받을 것이 생기거나, timeoutMs가 지나거나, Wake가 불릴 때까지 기다린다. InfiniteTimeout이면
    // 시간 제한이 없다. 받는 스레드가 부른다.
    Result<NetWaitOutcome> TryWaitReadable(uint32 timeoutMs) noexcept;

    // 기다리는 스레드를 깨운다. 기다리는 중이 아니면 다음 대기가 바로 돌아온다.
    void Wake() noexcept;

    // 같은 설정으로 새 포트에 다시 연다. NAT가 주소를 바꾸거나 망을 옮긴 상황을 만든다. 받지 않은
    // datagram은 사라진다. 실패하면 이전 소켓이 그대로다.
    Result<void> TryRebind() noexcept;

    // 묶인 주소다. 모든 망에 열었으면 주소 부분이 0이고 포트만 뜻이 있다.
    NetAddress LocalAddress() const noexcept;

    // 이 소켓의 시각이다. OS 소켓은 단조 시각, 메모리 소켓은 그 망의 가상 시각이다.
    uint64 NowNs() const noexcept;

    // 조건 시뮬레이터다. 소켓이 살아 있는 동안 유효하다. 시뮬레이터가 빠진 빌드에서는 null이다.
    NetConditionSimulator* Simulator() noexcept;

    struct State;

private:
    explicit NetSocket(UniquePtr<State> state) noexcept;

    UniquePtr<State> state_;
};

} // namespace rocks::net
