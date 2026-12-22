#pragma once

#include <NetBase/NetAddress.h>
#include <NetTransport/NetProtocol.h>

namespace rocks::net {

// 열어서 처리를 기다리는 패킷이다. 끝점의 pool에서 빌린다.
struct NetReceivedPacket {
    uint64 number = 0;
    uint64 receiveNs = 0;
    NetAddress address;
    uint32 datagramBytes = 0;
    uint32 bodyBytes = 0;
    uint8 body[NetMaxBodyBytes];
};

} // namespace rocks::net
