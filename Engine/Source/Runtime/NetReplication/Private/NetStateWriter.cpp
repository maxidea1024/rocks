#include "NetStateWriter.h"

#include "NetServerReferences.h"
#include "NetStateWire.h"

#include <NetBase/NetMemory.h>
#include <NetTransport/NetPacketWriter.h>

namespace rocks::net {

NetStateWriter::NetStateWriter(const NetServerReferences& shared, NamePool* names) noexcept
    : tokens(shared, names), records(NetAllocator()), calls(NetAllocator()), notes(NetAllocator()),
      parts(NetAllocator()), sums(NetAllocator()), sumReferences(names, shared.PlacedNames()),
      traffic(NetAllocator()) {
}

Result<void> NetStateWriter::TryInitialize(uint32 schemas, uint32 maxTokens,
                                           const NetRpcMeter& rpcs) noexcept {
    if (auto reserved = records.TryReserve(NetMaxPacketItems); !reserved) {
        return reserved;
    }

    if (auto reserved = calls.TryReserve(NetMaxPacketItems); !reserved) {
        return reserved;
    }

    if (auto sized = parts.TryResize(NetMaxObjectParts); !sized) {
        return sized;
    }

    if (auto reserved = tokens.TryReserve(maxTokens); !reserved) {
        return reserved;
    }

    if (auto sized = sums.TryResize(NetSumScratchBytes); !sized) {
        return sized;
    }

    if (auto sized = traffic.TryResize(schemas); !sized) {
        return sized;
    }

    if (auto ready = stats.TryInitialize(NetStatScope::Host); !ready) {
        return ready;
    }

    return rpcs.TryPrepare(sentCalls);
}

} // namespace rocks::net
