#pragma once

#include <NetBase/NetAddress.h>

#include "SocketApi.h"

namespace rocks::net {

// OS 소켓 주소와 NetAddress 사이의 변환이다.

struct NetSockaddr {
    sockaddr_storage storage = {};
    SocketAddressLength length = 0;

    sockaddr* Get() noexcept {
        return reinterpret_cast<sockaddr*>(&storage);
    }

    const sockaddr* Get() const noexcept {
        return reinterpret_cast<const sockaddr*>(&storage);
    }
};

// IPv4·IPv6이 아니면 빈 주소다. mapped 주소는 IPv4가 된다.
NetAddress FromSockaddr(const sockaddr* address) noexcept;

// family는 소켓의 주소 체계(AF_INET·AF_INET6)다. IPv6 소켓에는 IPv4를 mapped 주소로 쓴다. IPv4
// 소켓에 IPv6 주소를 쓰거나 IP가 아니면 false다.
bool ToSockaddr(const NetAddress& address, int family, NetSockaddr& result) noexcept;

} // namespace rocks::net
