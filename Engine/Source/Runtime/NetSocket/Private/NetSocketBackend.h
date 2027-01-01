#pragma once

#include <NetSocket/NetSocket.h>

namespace rocks::net {

// 소켓 구현 하나다. 각 함수의 계약은 NetSocket의 같은 이름 함수와 같다. 조건 시뮬레이터는 이 위에
// 있다.
class NetSocketBackend {
public:
    virtual ~NetSocketBackend() noexcept = default;

    virtual Result<NetReceived> Receive(Span<NetReceiveSlot> slots,
                                        NetStatBlock& stats) noexcept = 0;
    virtual Result<uint32> Send(Span<const NetSendDatagram> datagrams,
                                NetStatBlock& stats) noexcept = 0;
    virtual Result<NetWaitOutcome> Wait(uint32 timeoutMs) noexcept = 0;
    virtual void Wake() noexcept = 0;
    virtual Result<void> Rebind() noexcept = 0;
    virtual NetAddress LocalAddress() const noexcept = 0;
    virtual uint64 NowNs() const noexcept = 0;
};

// OS의 UDP 소켓을 연다. 플랫폼 폴더의 소스가 정의한다.
Result<UniquePtr<NetSocketBackend>> TryOpenUdpSocket(const NetSocketDesc& desc) noexcept;

// 메모리 망에 노드를 연다. node가 0이면 차례로 매긴다. 오류: 쓰이는 번호는 AlreadyExists.
Result<UniquePtr<NetSocketBackend>> TryOpenMemorySocket(NetMemoryNetwork& network,
                                                        uint32 node) noexcept;

} // namespace rocks::net
