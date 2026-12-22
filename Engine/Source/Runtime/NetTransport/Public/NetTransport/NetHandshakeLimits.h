#pragma once

#include <Base/Types.h>

namespace rocks::net {

// 서버의 handshake 방어 한도다(Docs/Design/GameNetworking 3.12절).
struct NetHandshakeLimits {
    // 끝나지 않은 handshake를 기억하는 수다(net.handshake.max_half_open).
    uint32 maxHalfOpen = 1024;
    // 초당 하는 키 합의(X25519) 수다(net.handshake.max_per_second). 넘치면 버린다.
    uint32 maxPerSecond = 2000;
    // 부하 상태로 보고 모두에게 쿠키를 요구하는 기준이다(net.handshake.cookie_threshold).
    uint32 cookieHalfOpen = 256;
    uint32 cookieHellosPerSecond = 200;
    // 주소 prefix(IPv4 /32, IPv6 /64)마다 초당 Hello 수와 몰아서 쓸 수 있는 수다. 쿠키로 확인되지
    // 않은 주소가 넘으면 쿠키를 요구하고, 확인된 주소가 넘으면 버린다.
    uint32 prefixPerSecond = 20;
    uint32 prefixBurst = 40;
    // handshake 하나를 기억하는 시간이다(net.conn.handshake_timeout과 같게 둔다).
    uint64 halfOpenNs = 5'000'000'000;
};

} // namespace rocks::net
