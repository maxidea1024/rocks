#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <NetBase/NetAddress.h>
#include <NetBase/NetMemory.h>

namespace rocks::net {

// 전달을 기다리는 datagram의 사본이다(메모리 망의 대기열, 조건 시뮬레이터).
struct NetHeldPacket {
    explicit NetHeldPacket(Allocator& allocator) noexcept : bytes(allocator) {
    }

    NetHeldPacket* next = nullptr;
    NetAddress address;
    uint64 dueNs = 0;
    // 같은 시각이면 먼저 넣은 것이 먼저 나간다.
    uint64 order = 0;
    Array<uint8> bytes;
};

// 패킷 자리의 모음이다. 돌려받은 자리와 그 byte 용량을 다시 쓰므로, 한 번 덥혀지면 할당하지 않는다.
// 잠금은 쓰는 쪽이 한다.
class NetHeldPacketPool {
public:
    NetHeldPacketPool() noexcept : packets_(NetAllocator()) {
    }

    NetHeldPacketPool(const NetHeldPacketPool&) = delete;
    NetHeldPacketPool& operator=(const NetHeldPacketPool&) = delete;

    // address·bytes를 담은 자리를 낸다. 메모리가 모자라면 null이다.
    NetHeldPacket* Take(const NetAddress& address, Span<const uint8> bytes) noexcept;

    void Return(NetHeldPacket& packet) noexcept {
        packet.next = free_;
        free_ = &packet;
    }

private:
    Array<UniquePtr<NetHeldPacket>> packets_;
    NetHeldPacket* free_ = nullptr;
};

} // namespace rocks::net
