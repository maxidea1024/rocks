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

constinit NetStat StatReplRecordsSent{
    "net.repl.records_sent", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,           NetStatUnit::Count,   "Object records sent, all connections"};

constinit NetStat StatReplOversize{
    "net.repl.oversize", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,       NetStatUnit::Count,   "Object records not sent, larger than a message"};

constinit NetStat StatReplSlotsAwaitingReuse{"net.repl.slots_awaiting_reuse",
                                             NetStatKind::Gauge,
                                             NetStatScope::Host,
                                             NetStatAlways,
                                             NetStatUnit::Count,
                                             "Destroyed objects some connection has not confirmed"};

constinit NetStat StatReplCreated{"net.repl.created", NetStatKind::Counter,
                                  NetStatScope::Host, NetStatAlways,
                                  NetStatUnit::Count, "Objects created from received records"};

constinit NetStat StatReplDestroyed{"net.repl.destroyed", NetStatKind::Counter,
                                    NetStatScope::Host,   NetStatAlways,
                                    NetStatUnit::Count,   "Objects destroyed by received records"};

constinit NetStat StatReplCreateReplaced{
    "net.repl.create_replaced", NetStatKind::Counter,
    NetStatScope::Host,         NetStatAlways,
    NetStatUnit::Count,         "Received creates that replaced a live object"};

constinit NetStat StatReplDestroyUnknown{
    "net.repl.destroy_unknown", NetStatKind::Counter,
    NetStatScope::Host,         NetStatAlways,
    NetStatUnit::Count,         "Received destroys of objects that do not exist"};

constinit NetStat StatReplEpochSkipped{
    "net.repl.epoch_skipped", NetStatKind::Counter,
    NetStatScope::Host,       NetStatAlways,
    NetStatUnit::Count,       "State frames skipped, sent for another world"};

constinit NetStat StatReplApplyRetry{
    "net.repl.apply_retry", NetStatKind::Counter,
    NetStatScope::Host,     NetStatAlways,
    NetStatUnit::Count,     "Objects whose received values are written again later"};

constinit NetStat StatReplApplyRejected{
    "net.repl.apply_rejected", NetStatKind::Counter,
    NetStatScope::Host,        NetStatAlways,
    NetStatUnit::Count,        "Received values the object did not take"};

constinit NetStat StatReplLargeRecords{
    "net.repl.large_records", NetStatKind::Counter,
    NetStatScope::Host,       NetStatAlways,
    NetStatUnit::Count,       "Object records sent as a reliable message, larger than a packet"};

constinit NetStat StatReplDetached{
    "net.repl.detached", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,       NetStatUnit::Count,   "Objects kept after their replication stopped"};

constinit NetStat StatReplChecksumMismatch{
    "net.repl.checksum_mismatch", NetStatKind::Counter,
    NetStatScope::Host,           NetStatAlways,
    NetStatUnit::Count,           "Objects whose received state differs from the sent state"};

constinit NetStat StatReplTokens{"net.repl.tokens",  NetStatKind::Gauge,
                                 NetStatScope::Host, NetStatAlways,
                                 NetStatUnit::Count, "Names, assets and classes with a number"};

constinit NetStat StatReplTokenBytes{
    "net.repl.token_bytes", NetStatKind::Counter,
    NetStatScope::Host,     NetStatAlways,
    NetStatUnit::Bytes,     "Bytes sent as names, assets and classes instead of numbers"};

constinit NetStat StatReplTokensFull{
    "net.repl.tokens_full", NetStatKind::Counter,
    NetStatScope::Host,     NetStatAlways,
    NetStatUnit::Count,     "Names, assets and classes sent without a number, table full"};

constinit NetStat StatReplUnresolvedRefs{
    "net.repl.unresolved_refs", NetStatKind::Gauge,
    NetStatScope::Host,         NetStatAlways,
    NetStatUnit::Count,         "Received references whose object does not exist here"};

Result<void> TryRegisterNetReplicationStats() noexcept {
    NetStat* const stats[] = {
        &StatQuantizeClamped,        &StatQuantizeRejected,     &StatReplObjects,
        &StatReplDirtyObjects,       &StatReplQuantized,        &StatReplUnchanged,
        &StatReplMissedDirty,        &StatReplRecordsSent,      &StatReplOversize,
        &StatReplSlotsAwaitingReuse, &StatReplCreated,          &StatReplDestroyed,
        &StatReplCreateReplaced,     &StatReplDestroyUnknown,   &StatReplEpochSkipped,
        &StatReplApplyRetry,         &StatReplApplyRejected,    &StatReplLargeRecords,
        &StatReplDetached,           &StatReplChecksumMismatch, &StatReplTokens,
        &StatReplTokenBytes,         &StatReplTokensFull,       &StatReplUnresolvedRefs};
    return NetStatRegistry::TryRegister(stats);
}

} // namespace rocks::net
