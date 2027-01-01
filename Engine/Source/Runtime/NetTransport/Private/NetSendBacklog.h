#pragma once

#include <NetSocket/NetSocket.h>
#include <NetTransport/NetProtocol.h>

namespace rocks::net {

// 송신 버퍼가 차서 내지 못한 datagram을 다음 송신까지 든다. 끝점의 송신 문을 쥐고 쓴다.
class NetSendBacklog {
public:
    bool IsEmpty() const noexcept {
        return count_ == 0;
    }

    // 자리가 없으면 거짓이다.
    bool TryPush(const NetSendDatagram& datagram) noexcept;

    // 든 차례대로 낸다. 송신 버퍼가 다시 차면 나머지를 그대로 들고, 낸 수를 돌려준다. 오류는
    // NetSocket::TrySend의 것이다.
    Result<uint32> TrySend(NetSocket& socket, NetStatBlock& stats) noexcept;

private:
    static constexpr uint32 Capacity = 64;

    NetSendDatagram datagrams_[Capacity];
    uint8 bytes_[Capacity][NetMaxDatagramBytes];
    uint32 count_ = 0;
};

} // namespace rocks::net
