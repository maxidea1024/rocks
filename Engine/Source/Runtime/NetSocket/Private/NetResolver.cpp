#include <NetSocket/NetResolver.h>

#include "NetSockaddr.h"
#include "NetSocketLog.h"

namespace rocks::net {
namespace {

bool IsAsciiHostName(StringView host) noexcept {
    for (const char c : host) {
        // 제어 문자·공백·비ASCII byte를 막는다. NUL이 섞이면 OS가 앞부분만 본다.
        if (c <= ' ' || c > '~') {
            return false;
        }
    }

    return !host.IsEmpty() && host.ByteCount() <= NetMaxHostNameBytes;
}

ErrorCode ResolveErrorCode(int error) noexcept {
    if (error == EAI_NONAME || error == ResolveNoAddressError) {
        return ErrorCode::NotFound;
    }

    return error == EAI_MEMORY ? ErrorCode::OutOfMemory : ErrorCode::IoError;
}

} // namespace

Result<uint32> TryResolveNetHost(StringView host, uint16 port,
                                 Span<NetAddress> addresses) noexcept {
    if (!IsAsciiHostName(host) || port == 0 || addresses.IsEmpty()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const SocketApiScope api;
    if (!api.IsReady()) {
        return Result<uint32>::Failure(ErrorCode::IoError);
    }

    char name[NetMaxHostNameBytes + 1] = {};
    platform::MemoryCopy(name, host.Data(), host.ByteCount());
    addrinfo hints = {};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* found = nullptr;
    const int error = getaddrinfo(name, nullptr, &hints, &found);
    if (error != 0) {
        Log::Warning(LogNetSocket, "Resolving host {Host} failed with {Error}", host, error);
        return Result<uint32>::Failure(ResolveErrorCode(error));
    }

    uint32 count = 0;
    for (const addrinfo* entry = found; entry != nullptr && count < addresses.Size();
         entry = entry->ai_next) {
        const NetAddress address = FromSockaddr(entry->ai_addr).WithPort(port);
        bool known = !address.IsValid();
        for (uint32 index = 0; index < count; ++index) {
            known = known || addresses[index] == address;
        }

        if (!known) {
            addresses[count++] = address;
        }
    }

    freeaddrinfo(found);
    return count != 0 ? Result<uint32>::Success(count)
                      : Result<uint32>::Failure(ErrorCode::NotFound);
}

} // namespace rocks::net
