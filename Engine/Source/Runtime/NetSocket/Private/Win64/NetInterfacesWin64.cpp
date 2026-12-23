#include <NetBase/NetMemory.h>
#include <NetSocket/NetInterfaces.h>
#include <Platform/Memory.h>

#include "../NetSockaddr.h"
#include "../NetSocketLog.h"
#include "SocketApi.h"

namespace rocks::net {
namespace {

constexpr ULONG AdapterInitialBytes = 16U << 10;
// 크기를 묻고 받는 사이에 망이 늘 수 있다.
constexpr uint32 AdapterListAttempts = 4;
constexpr uint32 Ipv4Bits = 32;
// 이보다 긴 prefix(/31, /32)에는 broadcast 주소가 없다.
constexpr uint32 MaxBroadcastPrefixBits = 30;

NetAddress DirectedBroadcast(const NetAddress& address, uint32 prefixBits) noexcept {
    if (address.Kind() != NetAddressKind::Ipv4 || prefixBits > MaxBroadcastPrefixBits) {
        return NetAddress();
    }

    Ipv4Bytes bytes;
    platform::MemoryCopy(bytes.bytes, address.Bytes().Data(), Ipv4ByteCount);
    for (uint32 bit = prefixBits; bit < Ipv4Bits; ++bit) {
        bytes.bytes[bit / 8] = static_cast<uint8>(bytes.bytes[bit / 8] | (0x80U >> (bit % 8)));
    }

    return NetAddress::Ipv4(bytes, 0);
}

} // namespace

Result<void> TryListNetInterfaces(Array<NetInterface>& result) noexcept {
    constexpr ULONG Flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                            GAA_FLAG_SKIP_DNS_SERVER | GAA_FLAG_SKIP_FRIENDLY_NAME;
    // 항목이 8 byte 경계에 놓이도록 uint64로 잡는다.
    Array<uint64> storage(NetAllocator());
    ULONG byteCount = AdapterInitialBytes;
    ULONG status = ERROR_BUFFER_OVERFLOW;
    for (uint32 attempt = 0; attempt < AdapterListAttempts && status == ERROR_BUFFER_OVERFLOW;
         ++attempt) {
        if (auto sized = storage.TryResize(byteCount / sizeof(uint64) + 1); !sized) {
            return sized;
        }

        byteCount = static_cast<ULONG>(storage.Size() * sizeof(uint64));
        status = GetAdaptersAddresses(AF_UNSPEC, Flags, nullptr,
                                      reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.Data()),
                                      &byteCount);
    }

    if (status == ERROR_NO_DATA) {
        return Result<void>::Success();
    }

    if (status != ERROR_SUCCESS) {
        Log::Warning(LogNetSocket, "GetAdaptersAddresses failed with {Error}",
                     static_cast<uint32>(status));
        return Result<void>::Failure(ErrorCode::IoError);
    }

    const auto* adapter = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(storage.Data());
    for (; adapter != nullptr; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp) {
            continue;
        }

        const auto* unicast = adapter->FirstUnicastAddress;
        for (; unicast != nullptr; unicast = unicast->Next) {
            NetInterface entry;
            entry.address = FromSockaddr(unicast->Address.lpSockaddr);
            entry.isLoopback = adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK;
            entry.supportsMulticast = (adapter->Flags & IP_ADAPTER_NO_MULTICAST) == 0;
            entry.index = entry.address.Kind() == NetAddressKind::Ipv6 ? adapter->Ipv6IfIndex
                                                                       : adapter->IfIndex;
            if (!entry.isLoopback) {
                entry.broadcast = DirectedBroadcast(entry.address, unicast->OnLinkPrefixLength);
            }

            if (entry.address.IsValid()) {
                if (auto added = result.TryPushBack(entry); !added) {
                    return added;
                }
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::net
