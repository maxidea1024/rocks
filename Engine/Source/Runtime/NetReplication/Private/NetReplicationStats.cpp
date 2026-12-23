#include <NetReplication/NetReplicationStats.h>

#include <NetBase/NetStatRegistry.h>

namespace rocks::net {

constinit NetStat StatQuantizeClamped{
    "net.quantize.clamped", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,          NetStatUnit::Count,   "Replicated values cut to their range"};
constinit NetStat StatQuantizeRejected{
    "net.quantize.rejected", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,           NetStatUnit::Count,   "Replicated values not sent, over their limit"};

Result<void> TryRegisterNetReplicationStats() noexcept {
    NetStat* const stats[] = {&StatQuantizeClamped, &StatQuantizeRejected};
    return NetStatRegistry::TryRegister(stats);
}

} // namespace rocks::net
