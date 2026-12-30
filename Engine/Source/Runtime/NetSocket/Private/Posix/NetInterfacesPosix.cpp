#include <NetSocket/NetInterfaces.h>

#include "../NetSockaddr.h"
#include "../NetSocketLog.h"
#include "SocketApi.h"

namespace rocks::net {
namespace {

Result<void> AppendInterfaces(const ifaddrs* entry, Array<NetInterface>& result) noexcept {
    for (; entry != nullptr; entry = entry->ifa_next) {
        if (entry->ifa_addr == nullptr || (entry->ifa_flags & IFF_UP) == 0) {
            continue;
        }

        NetInterface found;
        found.address = FromSockaddr(entry->ifa_addr);
        if (!found.address.IsValid()) {
            continue; // IP가 아닌 항목이다.
        }

        found.index = if_nametoindex(entry->ifa_name);
        found.isLoopback = (entry->ifa_flags & IFF_LOOPBACK) != 0;
        found.supportsMulticast = (entry->ifa_flags & IFF_MULTICAST) != 0;
        if (found.address.Kind() == NetAddressKind::Ipv4 &&
            (entry->ifa_flags & IFF_BROADCAST) != 0 && entry->ifa_broadaddr != nullptr) {
            found.broadcast = FromSockaddr(entry->ifa_broadaddr);
        }

        if (auto added = result.TryPushBack(found); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> TryListNetInterfaces(Array<NetInterface>& result) noexcept {
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0) {
        Log::Warning(LogNetSocket, "getifaddrs failed with {Error}", errno);
        return Result<void>::Failure(ErrorCode::IoError);
    }

    auto appended = AppendInterfaces(list, result);
    freeifaddrs(list);
    return appended;
}

} // namespace rocks::net
