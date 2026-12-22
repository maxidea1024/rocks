#pragma once

#include <NetBase/NetAddress.h>

namespace rocks::net {

// LAN 찾기가 쓰는 IPv6 multicast 그룹이다(ff12::526f:636b). 등록하지 않은 그룹이고 link 안에서만
// 간다. scope는 망 번호이며, 소켓이 그룹에 들 때는 0이다.
inline NetAddress NetLanMulticastGroup(uint32 scope) noexcept {
    const Ipv6Bytes group = {{0xFF, 0x12, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x52, 0x6F, 0x63, 0x6B}};
    return NetAddress::Ipv6(group, 0, scope);
}

} // namespace rocks::net
