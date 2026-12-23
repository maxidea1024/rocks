#include <NetSocket/NetResolver.h>

#include <Base/NumericLimits.h>
#include <Core/Text/NumberText.h>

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

Result<NetTarget> TrySplitNetTarget(StringView text, uint16 defaultPort) noexcept {
    NetTarget target{text, defaultPort};
    StringView left;
    StringView right;
    if (text.Split(":", left, right)) {
        auto number = TryParseUInt32(right);
        if (!number || number.Value() > NumericLimits<uint16>::Max()) {
            return Result<NetTarget>::Failure(ErrorCode::InvalidArgument);
        }

        target = {left, static_cast<uint16>(number.Value())};
    }

    return target.port != 0 && IsAsciiHostName(target.host)
               ? Result<NetTarget>::Success(target)
               : Result<NetTarget>::Failure(ErrorCode::InvalidArgument);
}

Result<uint32> TryResolveNetTarget(StringView text, uint16 defaultPort,
                                   Span<NetAddress> addresses) noexcept {
    if (addresses.IsEmpty()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto parsed = NetAddress::TryParse(text, defaultPort)) {
        addresses[0] = parsed.Value();
        return Result<uint32>::Success(1);
    }

    auto target = TrySplitNetTarget(text, defaultPort);
    return target ? TryResolveNetHost(target.Value().host, target.Value().port, addresses)
                  : Result<uint32>::Failure(target.Error());
}

} // namespace rocks::net
