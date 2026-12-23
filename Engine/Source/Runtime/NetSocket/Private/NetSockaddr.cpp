#include "NetSockaddr.h"

#include <Platform/Memory.h>

namespace rocks::net {
namespace {

constexpr usize MappedMarkerOffset = 10;
constexpr usize MappedAddressOffset = 12;
constexpr uint8 MappedMarker = 0xFF;

} // namespace

NetAddress FromSockaddr(const sockaddr* address) noexcept {
    if (address->sa_family == AF_INET) {
        sockaddr_in source;
        platform::MemoryCopy(&source, address, sizeof(source));
        Ipv4Bytes bytes;
        platform::MemoryCopy(bytes.bytes, &source.sin_addr, Ipv4ByteCount);
        return NetAddress::Ipv4(bytes, ntohs(source.sin_port));
    }

    if (address->sa_family == AF_INET6) {
        sockaddr_in6 source;
        platform::MemoryCopy(&source, address, sizeof(source));
        Ipv6Bytes bytes;
        platform::MemoryCopy(bytes.bytes, &source.sin6_addr, Ipv6ByteCount);
        return NetAddress::Ipv6(bytes, ntohs(source.sin6_port),
                                static_cast<uint32>(source.sin6_scope_id));
    }

    return NetAddress();
}

bool ToSockaddr(const NetAddress& address, int family, NetSockaddr& result) noexcept {
    const bool v4 = address.Kind() == NetAddressKind::Ipv4;
    if (!address.IsIp() || (family == AF_INET && !v4)) {
        return false;
    }

    result = NetSockaddr{};
    if (family == AF_INET) {
        sockaddr_in target = {};
        target.sin_family = AF_INET;
        target.sin_port = htons(address.Port());
        platform::MemoryCopy(&target.sin_addr, address.Bytes().Data(), Ipv4ByteCount);
        platform::MemoryCopy(&result.storage, &target, sizeof(target));
        result.length = sizeof(target);
        return true;
    }

    sockaddr_in6 target = {};
    target.sin6_family = AF_INET6;
    target.sin6_port = htons(address.Port());
    uint8* bytes = reinterpret_cast<uint8*>(&target.sin6_addr);
    if (v4) {
        bytes[MappedMarkerOffset] = MappedMarker;
        bytes[MappedMarkerOffset + 1] = MappedMarker;
        platform::MemoryCopy(bytes + MappedAddressOffset, address.Bytes().Data(), Ipv4ByteCount);
    } else {
        platform::MemoryCopy(bytes, address.Bytes().Data(), Ipv6ByteCount);
        target.sin6_scope_id = address.Number();
    }

    platform::MemoryCopy(&result.storage, &target, sizeof(target));
    result.length = sizeof(target);
    return true;
}

} // namespace rocks::net
