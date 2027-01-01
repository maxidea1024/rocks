#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <NetBase/NetAddress.h>

namespace rocks::net {

// 메모리 소켓이 보내는 모습이다. Blocked는 OS의 송신 버퍼가 찬 것처럼 하나도 내지 못하고 0을
// 돌려준다. OnePerCall은 버퍼에 자리가 조금씩 나는 것처럼 부를 때마다 하나만 낸다. Failing은
// IoError로 실패한다.
enum class NetMemorySending : uint8 {
    Open,
    Blocked,
    OnePerCall,
    Failing
};

class NetSocketBackend;

inline constexpr usize NetMemoryDefaultQueueBytes = usize{4} << 20;

struct NetMemoryNetworkDesc {
    // 노드 하나의 수신 대기열 상한이다. 넘치는 datagram은 버리고 받는 쪽이
    // net.socket.recv_overflow로 센다.
    usize queueBytes = NetMemoryDefaultQueueBytes;
    // 가상 시각의 시작 값이다. 0이 아닌 값으로 시작해 "시각 없음"과 섞이지 않게 한다.
    uint64 startTimeNs = 1'000'000'000;
};

// 프로세스 안의 가짜 망이다(Docs/Design/GameNetworking 3.1·11.4절). 여기에 연 소켓끼리만 datagram을
// 주고받고, 시각은 호출자가 넣는다. 그래서 시험이 실제로 기다리지 않고 같은 순서로 다시 돈다.
//
// 전달은 즉시다. 지연·손실은 소켓의 조건 시뮬레이터가 만든다. 없는 노드로 보낸 datagram은 UDP처럼
// 조용히 사라진다.
//
// 사용 예:
//   NetMemoryNetwork network;
//   if (auto ready = network.TryInitialize({}); !ready) { return; }
//   NetSocketDesc desc;
//   desc.memoryNetwork = &network;
//   auto server = NetSocket::TryOpen(desc);
//   auto client = NetSocket::TryOpen(desc);
//   ... client가 server.Value().LocalAddress()로 보낸다 ...
//   network.Advance(16'666'667);            // 다음 tick
//
// 아무 스레드에서나 부른다. 이 망에 연 소켓을 모두 닫은 뒤에 없앤다(남아 있으면 Fatal).
class ROCKS_NETSOCKET_API NetMemoryNetwork {
public:
    NetMemoryNetwork() noexcept;
    ~NetMemoryNetwork() noexcept;

    NetMemoryNetwork(const NetMemoryNetwork&) = delete;
    NetMemoryNetwork& operator=(const NetMemoryNetwork&) = delete;

    // 한 번만 부른다(두 번째는 AlreadyExists). 오류: OutOfMemory.
    Result<void> TryInitialize(const NetMemoryNetworkDesc& desc) noexcept;

    uint64 NowNs() const noexcept;

    // 시각을 앞으로 옮긴다. 뒤로는 가지 않는다(이전 값이면 그대로다). 기다리는 소켓을 깨운다.
    void SetTime(uint64 nowNs) noexcept;
    void Advance(uint64 elapsedNs) noexcept;

    // 이 주소의 소켓을 고장 낸다. OS가 소켓을 거둬 간 것처럼 받기와 보내기가 IoError로 실패하고,
    // 다시 열면(TryRebind) 낫는다. 없는 주소면 거짓이다.
    //   REQUIRE(network.BreakSocket(client.LocalAddress()));
    bool BreakSocket(const NetAddress& address) noexcept;

    // 이 주소의 소켓이 보내는 것만 바꾼다. 받기는 그대로다. Failing은 다시 열면(TryRebind) 낫는다.
    // 없는 주소면 거짓이다.
    //   REQUIRE(network.SetSending(server.LocalAddress(), NetMemorySending::Blocked));
    bool SetSending(const NetAddress& address, NetMemorySending sending) noexcept;

    struct State;

private:
    friend Result<UniquePtr<NetSocketBackend>> TryOpenMemorySocket(NetMemoryNetwork& network,
                                                                   uint32 node) noexcept;

    UniquePtr<State> state_;
};

} // namespace rocks::net
