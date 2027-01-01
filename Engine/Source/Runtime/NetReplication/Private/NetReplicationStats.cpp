#include <NetReplication/NetReplicationStats.h>

#include <NetBase/NetStatRegistry.h>
#include <NetReplication/NetRpcStats.h>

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
constinit NetStat StatReplQuantizedShared{
    "net.repl.quantized_shared", NetStatKind::Counter,
    NetStatScope::Host,          NetStatAlways,
    NetStatUnit::Count,          "Written fields quantized by shared jobs"};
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

constinit NetStat StatDeltaPartial{
    "net.delta.partial", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,       NetStatUnit::Count,   "NetDelta fields written without some members"};

constinit NetStat StatDeltaWhole{"net.delta.whole",  NetStatKind::Counter,
                                 NetStatScope::Host, NetStatAlways,
                                 NetStatUnit::Count, "NetDelta fields written whole in an update"};

constinit NetStat StatDeltaUnitsSkipped{
    "net.delta.units_skipped",
    NetStatKind::Counter,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "Member groups of NetDelta fields left out because the client already has them"};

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

constinit NetStat StatReplDestroyIgnored{
    "net.repl.destroy_ignored", NetStatKind::Counter,
    NetStatScope::Host,         NetStatAlways,
    NetStatUnit::Count,         "Received destroys of objects that wait to be kept"};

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

constinit NetStat StatReplApplyDropped{
    "net.repl.apply_dropped", NetStatKind::Counter,
    NetStatScope::Host,       NetStatAlways,
    NetStatUnit::Count,       "Received changes for objects the game destroyed here"};

constinit NetStat StatReplEntriesSkipped{
    "net.repl.entries_skipped",
    NetStatKind::Counter,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "Received elements over the container limit, taken when sent again"};

constinit NetStat StatReplInitialOverwritten{
    "net.repl.initial_overwritten",
    NetStatKind::Counter,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "First received values that the new object overwrote, written again"};

constinit NetStat StatReplSuppressedNotifications{
    "net.repl.suppressed_notifications",
    NetStatKind::Counter,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "Notifications lost because code changed an object while a received value was written"};

constinit NetStat StatReplFinishFailed{
    "net.repl.finish_failed", NetStatKind::Counter,
    NetStatScope::Host,       NetStatAlways,
    NetStatUnit::Count,       "Received objects and subobjects that failed to start"};

constinit NetStat StatReplPreviousLost{
    "net.repl.previous_lost", NetStatKind::Counter,
    NetStatScope::Host,       NetStatAlways,
    NetStatUnit::Count,       "Received values whose previous value could not be copied"};

constinit NetStat StatReplLargeRecords{
    "net.repl.large_records", NetStatKind::Counter,
    NetStatScope::Host,       NetStatAlways,
    NetStatUnit::Count,       "Object records sent as a reliable message, larger than a packet"};

constinit NetStat StatReplLargeWaiting{
    "net.repl.large_waiting", NetStatKind::Counter,
    NetStatScope::Host,       NetStatAlways,
    NetStatUnit::Count,       "Times a large record waited for room in the message queue"};

constinit NetStat StatReplDeferred{
    "net.repl.deferred", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,       NetStatUnit::Count,   "Fields and large records put off, out of memory"};

constinit NetStat StatReplDetached{
    "net.repl.detached", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,       NetStatUnit::Count,   "Objects kept after their replication stopped"};

constinit NetStat StatReplDetachedUnfinished{"net.repl.detached_unfinished",
                                             NetStatKind::Counter,
                                             NetStatScope::Host,
                                             NetStatAlways,
                                             NetStatUnit::Count,
                                             "Objects kept without their last received values"};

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
    NetStatUnit::Count,     "Names, assets and classes captured without a number, table full"};

constinit NetStat StatReplPlacedNames{
    "net.repl.placed_names", NetStatKind::Gauge,
    NetStatScope::Host,      NetStatAlways,
    NetStatUnit::Count,      "Level objects that are not replicated and that fields refer to"};

constinit NetStat StatReplPlacedNamesFull{
    "net.repl.placed_names_full", NetStatKind::Counter,
    NetStatScope::Host,           NetStatAlways,
    NetStatUnit::Count,           "References to level objects sent as null, table full"};

constinit NetStat StatReplResyncRequests{
    "net.repl.resync_requests", NetStatKind::Counter,
    NetStatScope::Host,         NetStatAlways,
    NetStatUnit::Count,         "Objects a client asked for again because their state differed"};

constinit NetStat StatReplUnresolvedRefs{
    "net.repl.unresolved_refs", NetStatKind::Gauge,
    NetStatScope::Host,         NetStatAlways,
    NetStatUnit::Count,         "Received references whose object does not exist here"};

constinit NetStat StatReplWaitingParent{
    "net.repl.waiting_parent", NetStatKind::Gauge,
    NetStatScope::Host,        NetStatAlways,
    NetStatUnit::Count,        "Received objects that wait for the object they are attached to"};

constinit NetStat StatReplAssetWaiting{
    "net.repl.asset_waiting", NetStatKind::Gauge,
    NetStatScope::Host,       NetStatAlways,
    NetStatUnit::Count,       "Received objects whose prefab is still loading"};

constinit NetStat StatReplAssetFailed{
    "net.repl.asset_failed", NetStatKind::Counter,
    NetStatScope::Host,      NetStatAlways,
    NetStatUnit::Count,      "Prefabs the server spawned from that this client cannot use"};

constinit NetStat StatReplCompanions{
    "net.repl.companions", NetStatKind::Gauge,
    NetStatScope::Host,    NetStatAlways,
    NetStatUnit::Count,    "Actors that clients only create and destroy with their prefab"};

constinit NetStat StatReplClientWrites{
    "net.repl.client_writes", NetStatKind::Counter,
    NetStatScope::Host,       NetStatAlways,
    NetStatUnit::Count,       "Writes by this client to fields the server replicates"};

constinit NetStat StatReplLevelBlocks{
    "net.repl.level_blocks", NetStatKind::Gauge, NetStatScope::Host,
    NetStatAlways,           NetStatUnit::Count, "Levels whose placed objects are replicated"};

constinit NetStat StatReplLevelBlockPending{
    "net.repl.level_block_pending",
    NetStatKind::Gauge,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "Levels a connection loaded and does not have the object numbers of"};

constinit NetStat StatReplUntouchedObjects{
    "net.repl.untouched_objects", NetStatKind::Gauge,
    NetStatScope::Host,           NetStatAlways,
    NetStatUnit::Count,           "Placed objects that are as they were saved and are not sent"};

constinit NetStat StatReplLevelReports{
    "net.repl.level_reports", NetStatKind::Counter,
    NetStatScope::Host,       NetStatAlways,
    NetStatUnit::Count,       "Levels reported as loaded by connections"};

constinit NetStat StatReplLevelLateBinds{
    "net.repl.level_late_binds", NetStatKind::Counter,
    NetStatScope::Host,          NetStatAlways,
    NetStatUnit::Count,          "Numbers sent for placed objects that began to replicate later"};

constinit NetStat StatReplLevelReloads{
    "net.repl.level_reloads", NetStatKind::Counter,
    NetStatScope::Host,       NetStatAlways,
    NetStatUnit::Count,       "Levels a connection was asked to load again"};

constinit NetStat StatReplStaleBlockRecords{
    "net.repl.stale_block_records",
    NetStatKind::Counter,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "Received records of objects in a level that is unloaded here"};

Result<void> TryRegisterNetReplicationStats() noexcept {
    NetStat* const stats[] = {&StatQuantizeClamped,
                              &StatQuantizeRejected,
                              &StatReplObjects,
                              &StatReplDirtyObjects,
                              &StatReplQuantized,
                              &StatReplQuantizedShared,
                              &StatReplUnchanged,
                              &StatReplMissedDirty,
                              &StatReplRecordsSent,
                              &StatReplOversize,
                              &StatDeltaPartial,
                              &StatDeltaWhole,
                              &StatDeltaUnitsSkipped,
                              &StatReplSlotsAwaitingReuse,
                              &StatReplCreated,
                              &StatReplDestroyed,
                              &StatReplCreateReplaced,
                              &StatReplDestroyUnknown,
                              &StatReplDestroyIgnored,
                              &StatReplEpochSkipped,
                              &StatReplApplyRetry,
                              &StatReplApplyRejected,
                              &StatReplLargeRecords,
                              &StatReplDetached,
                              &StatReplChecksumMismatch,
                              &StatReplTokens,
                              &StatReplTokenBytes,
                              &StatReplTokensFull,
                              &StatReplPlacedNames,
                              &StatReplPlacedNamesFull,
                              &StatReplResyncRequests,
                              &StatReplUnresolvedRefs,
                              &StatReplWaitingParent,
                              &StatReplAssetWaiting,
                              &StatReplAssetFailed,
                              &StatReplCompanions,
                              &StatReplClientWrites,
                              &StatReplLargeWaiting,
                              &StatReplDeferred,
                              &StatReplApplyDropped,
                              &StatReplEntriesSkipped,
                              &StatReplDetachedUnfinished,
                              &StatReplInitialOverwritten,
                              &StatReplSuppressedNotifications,
                              &StatReplFinishFailed,
                              &StatReplPreviousLost,
                              &StatReplLevelBlocks,
                              &StatReplLevelBlockPending,
                              &StatReplUntouchedObjects,
                              &StatReplLevelReports,
                              &StatReplLevelLateBinds,
                              &StatReplLevelReloads,
                              &StatReplStaleBlockRecords};
    if (auto registered = NetStatRegistry::TryRegister(stats); !registered) {
        return registered;
    }

    return TryRegisterNetRpcStats();
}

} // namespace rocks::net
