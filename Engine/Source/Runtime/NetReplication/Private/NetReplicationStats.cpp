#include <NetReplication/NetReplicationStats.h>

#include <NetBase/NetStatRegistry.h>

namespace rocks::net {

constinit NetStat StatQuantizeClamped{
    "net.quantize.clamped", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,          NetStatUnit::Count,   "Replicated values cut to their range"};
constinit NetStat StatQuantizeRejected{
    "net.quantize.rejected", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,           NetStatUnit::Count,   "Replicated values not sent, over their limit"};

constinit NetStat StatReplObjects{"net.repl.objects", NetStatKind::Gauge,
                                  NetStatScope::Host, NetStatAlways,
                                  NetStatUnit::Count, "Objects in the replication state store"};
constinit NetStat StatReplDirtyObjects{
    "net.repl.dirty_objects", NetStatKind::Counter,
    NetStatScope::Host,       NetStatAlways,
    NetStatUnit::Count,       "Objects with written fields, per send pass"};
constinit NetStat StatReplQuantized{"net.repl.quantized", NetStatKind::Counter,
                                    NetStatScope::Host,   NetStatAlways,
                                    NetStatUnit::Count,   "Written fields quantized"};
constinit NetStat StatReplUnchanged{"net.repl.unchanged_after_quantize",
                                    NetStatKind::Counter,
                                    NetStatScope::Host,
                                    NetStatAlways,
                                    NetStatUnit::Count,
                                    "Written fields whose quantized value did not change"};

constinit NetStat StatReplMissedDirty{
    "net.repl.missed_dirty", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,           NetStatUnit::Count,   "Fields found changed without being marked"};

Result<void> TryRegisterNetReplicationStats() noexcept {
    NetStat* const stats[] = {&StatQuantizeClamped,  &StatQuantizeRejected, &StatReplObjects,
                              &StatReplDirtyObjects, &StatReplQuantized,    &StatReplUnchanged,
                              &StatReplMissedDirty};
    return NetStatRegistry::TryRegister(stats);
}

} // namespace rocks::net
