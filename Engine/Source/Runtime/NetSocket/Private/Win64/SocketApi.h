#pragma once

// 소켓 API 헤더(Windows)다. Windows SDK 헤더 쌍으로 감싼다(Docs/Design/UnityBuildPch.ko.md 6.1절).
// 플랫폼 공용 소스가 "SocketApi.h"로 include하고, NetSocket.Build.cs가 플랫폼 폴더를 private
// include 디렉터리로 더한다(그 밖의 플랫폼은 Private/Posix/SocketApi.h).
#include <Platform/Win64/WindowsHeadersBegin.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <mswsock.h>
#include <iphlpapi.h>
#include <Platform/Win64/WindowsHeadersEnd.h>

namespace rocks::net {

using SocketAddressLength = int;
using NativeSocket = SOCKET;

inline int LastSocketError() noexcept {
    return WSAGetLastError();
}

// getaddrinfo가 이름은 있으나 주소가 없을 때 내는 오류다. SDK는 EAI_NODATA를 EAI_NONAME과 같게 두고
// 이 값을 따로 낸다.
inline constexpr int ResolveNoAddressError = WSANO_DATA;

// 이 객체가 있는 동안 winsock을 쓸 수 있다. 프로세스 안에서 여럿이 겹쳐도 된다(winsock이 센다).
class SocketApiScope {
public:
    SocketApiScope() noexcept {
        WSADATA data;
        ready_ = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }

    ~SocketApiScope() noexcept {
        if (ready_) {
            WSACleanup();
        }
    }

    SocketApiScope(const SocketApiScope&) = delete;
    SocketApiScope& operator=(const SocketApiScope&) = delete;

    bool IsReady() const noexcept {
        return ready_;
    }

private:
    bool ready_ = false;
};

} // namespace rocks::net
