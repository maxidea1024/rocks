#include "NetSocketOptions.h"

#include <NetBase/NetMemory.h>
#include <NetSocket/NetInterfaces.h>
#include <Platform/Memory.h>

#include "NetSocketLog.h"

namespace rocks::net {
namespace {

void JoinMulticastGroup(NativeSocket socket, const NetAddress& group) noexcept {
    Array<NetInterface> interfaces(NetAllocator());
    if (auto listed = TryListNetInterfaces(interfaces); !listed) {
        Log::Warning(LogNetSocket, "Listing network interfaces failed with {Error}",
                     ErrorCodeName(listed.Error()));
        return;
    }

    for (const NetInterface& entry : interfaces) {
        // 망마다 link-local 주소가 하나 있다. 그것만 보면 같은 망에 두 번 들지 않는다.
        if (entry.address.Kind() != NetAddressKind::Ipv6 || !entry.supportsMulticast ||
            entry.isLoopback || entry.address.Number() == 0) {
            continue;
        }

        ipv6_mreq request = {};
        platform::MemoryCopy(&request.ipv6mr_multiaddr, group.Bytes().Data(), Ipv6ByteCount);
        request.ipv6mr_interface = entry.index;
        if (setsockopt(socket, IPPROTO_IPV6, IPV6_JOIN_GROUP,
                       reinterpret_cast<const char*>(&request), sizeof(request)) != 0) {
            Log::Info(LogNetSocket,
                      "Joining multicast group {Group} on interface {Index} failed "
                      "with {Error}",
                      group, entry.index, LastSocketError());
        }
    }
}

} // namespace

void ApplyLanOptions(NativeSocket socket, int family, const NetSocketDesc& desc) noexcept {
    if (desc.allowBroadcast) {
        const int enabled = 1;
        if (setsockopt(socket, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&enabled),
                       sizeof(enabled)) != 0) {
            Log::Warning(LogNetSocket, "Enabling broadcast failed with {Error}", LastSocketError());
        }
    }

    if (family == AF_INET6 && desc.multicastGroup.Kind() == NetAddressKind::Ipv6) {
        JoinMulticastGroup(socket, desc.multicastGroup);
    }
}

} // namespace rocks::net
