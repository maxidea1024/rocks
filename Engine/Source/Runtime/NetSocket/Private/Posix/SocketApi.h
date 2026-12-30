#pragma once

// 소켓 API 헤더(macOS·iOS·Android·Linux)다. 플랫폼 공용 소스가 "SocketApi.h"로
// include한다(Windows는 Private/Win64/SocketApi.h).

// Apple 헤더는 이것이 있어야 IPV6_DONTFRAG를 선언한다. 다른 플랫폼에서는 쓰이지 않는다.
#ifndef __APPLE_USE_RFC_3542
#define __APPLE_USE_RFC_3542 1
#endif

#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <unistd.h>

namespace rocks::net {

using SocketAddressLength = socklen_t;
using NativeSocket = int;

inline int LastSocketError() noexcept {
    return errno;
}

// getaddrinfo가 이름은 있으나 주소가 없을 때 내는 오류다. POSIX 표준에서 빠진 값이라 없는 libc가
// 있다.
#if defined(EAI_NODATA)
inline constexpr int ResolveNoAddressError = EAI_NODATA;
#else
inline constexpr int ResolveNoAddressError = EAI_NONAME;
#endif

// Windows의 WSAStartup 자리다. POSIX는 준비할 것이 없다.
class SocketApiScope {
public:
    SocketApiScope() noexcept = default;
    SocketApiScope(const SocketApiScope&) = delete;
    SocketApiScope& operator=(const SocketApiScope&) = delete;

    bool IsReady() const noexcept {
        return true;
    }
};

} // namespace rocks::net
