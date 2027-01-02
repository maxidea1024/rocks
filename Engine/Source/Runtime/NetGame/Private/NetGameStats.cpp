#include <NetGame/NetGameStats.h>

#include <NetBase/NetStatRegistry.h>

namespace rocks::net {

constinit NetStat StatTickMeasuredHz{
    "net.tick.measured_hz", NetStatKind::Gauge, NetStatScope::Host,
    NetStatAlways,          NetStatUnit::Hertz, "Server ticks that ran in the last second"};
constinit NetStat StatTickDurationMs{
    "net.tick.duration_ms", NetStatKind::Histogram,    NetStatScope::Host,
    NetStatAlways,          NetStatUnit::Milliseconds, "Work of one server tick without waiting"};
constinit NetStat StatTickDropped{
    "net.tick.dropped", NetStatKind::Counter,
    NetStatScope::Host, NetStatAlways,
    NetStatUnit::Count, "Server ticks skipped because the server fell behind"};
constinit NetStat StatTickOverrun{
    "net.tick.overrun", NetStatKind::Counter,
    NetStatScope::Host, NetStatAlways,
    NetStatUnit::Count, "Server ticks that worked longer than the tick interval"};
constinit NetStat StatTickNetworkMs{
    "net.tick.network_ms",     NetStatKind::Histogram,
    NetStatScope::Host,        NetStatAlways,
    NetStatUnit::Milliseconds, "Network work of one server tick, receiving and sending"};
// NetStage의 차례다.
constinit NetStat StatTickStageMs[NetStageCount] = {
    {"net.tick.stage.receive.socket.ms", NetStatKind::Histogram, NetStatScope::Host,
     NetStatDetailed, NetStatUnit::Milliseconds,
     "Taking datagrams from the socket, handshakes and decryption"},
    {"net.tick.stage.receive.process.ms", NetStatKind::Histogram, NetStatScope::Host,
     NetStatDetailed, NetStatUnit::Milliseconds,
     "Handling received packets and messages, and starting players"},
    {"net.tick.stage.send.prepare.ms", NetStatKind::Histogram, NetStatScope::Host, NetStatDetailed,
     NetStatUnit::Milliseconds, "Following registrations, owners, views and places before sending"},
    {"net.tick.stage.send.capture.ms", NetStatKind::Histogram, NetStatScope::Host, NetStatDetailed,
     NetStatUnit::Milliseconds, "Quantizing the fields that changed"},
    {"net.tick.stage.send.judge.ms", NetStatKind::Histogram, NetStatScope::Host, NetStatDetailed,
     NetStatUnit::Milliseconds, "Asking filters and judging distances"},
    {"net.tick.stage.send.apply.ms", NetStatKind::Histogram, NetStatScope::Host, NetStatDetailed,
     NetStatUnit::Milliseconds,
     "Applying what entered or left, and queueing objects, RPCs and messages"},
    {"net.tick.stage.send.share.ms", NetStatKind::Histogram, NetStatScope::Host, NetStatDetailed,
     NetStatUnit::Milliseconds, "Making what several connections send"},
    {"net.tick.stage.send.write.ms", NetStatKind::Histogram, NetStatScope::Host, NetStatDetailed,
     NetStatUnit::Milliseconds, "Writing and sealing the packets of every connection"},
    {"net.tick.stage.send.flush.ms", NetStatKind::Histogram, NetStatScope::Host, NetStatDetailed,
     NetStatUnit::Milliseconds, "Writing datagrams to the socket"},
    {"net.tick.stage.send.finish.ms", NetStatKind::Histogram, NetStatScope::Host, NetStatDetailed,
     NetStatUnit::Milliseconds, "Removing closed connections and publishing statistics"},
};
constinit NetStat StatTickCaptureWorkMs{
    "net.tick.stage.send.capture.work_ms",
    NetStatKind::Histogram,
    NetStatScope::Host,
    NetStatDetailed,
    NetStatUnit::Milliseconds,
    "Time all threads together took to quantize changed values"};
constinit NetStat StatTickJudgeWorkMs{"net.tick.stage.send.judge.work_ms",
                                      NetStatKind::Histogram,
                                      NetStatScope::Host,
                                      NetStatDetailed,
                                      NetStatUnit::Milliseconds,
                                      "Time all threads together took to judge the connections"};
constinit NetStat StatTickPrepareWorkMs{
    "net.tick.stage.send.prepare.work_ms",
    NetStatKind::Histogram,
    NetStatScope::Host,
    NetStatDetailed,
    NetStatUnit::Milliseconds,
    "Time all threads together took to read the places of moved actors"};
constinit NetStat StatTickApplyWorkMs{
    "net.tick.stage.send.apply.work_ms",
    NetStatKind::Histogram,
    NetStatScope::Host,
    NetStatDetailed,
    NetStatUnit::Milliseconds,
    "Time all threads together took to queue changed objects for the connections"};
constinit NetStat StatTickWriteWorkMs{"net.tick.stage.send.write.work_ms",
                                      NetStatKind::Histogram,
                                      NetStatScope::Host,
                                      NetStatDetailed,
                                      NetStatUnit::Milliseconds,
                                      "Time all threads together took to write the packets"};
constinit NetStat StatTickWorkers{
    "net.tick.stage.workers", NetStatKind::Histogram,
    NetStatScope::Host,       NetStatDetailed,
    NetStatUnit::Count,       "Most threads that worked on the sending of a tick at once"};
constinit NetStat StatTickRepaired{
    "net.tick.stage.repaired",
    NetStatKind::Counter,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "Times a job ran on a thread whose floating point settings had been changed"};
constinit NetStat StatTickWriteLongestMs{"net.tick.stage.send.write.longest_ms",
                                         NetStatKind::Histogram,
                                         NetStatScope::Host,
                                         NetStatDetailed,
                                         NetStatUnit::Milliseconds,
                                         "Time the slowest connection of a tick took to write"};
constinit NetStat StatMemTickAllocs{
    "net.mem.tick_allocs", NetStatKind::Histogram,
    NetStatScope::Host,    NetStatDetailed,
    NetStatUnit::Count,    "Network allocations made while a server tick received and sent"};
constinit NetStat StatMemTotalBytes{
    "net.mem.total_bytes", NetStatKind::Gauge, NetStatScope::Host,
    NetStatDetailed,       NetStatUnit::Bytes, "Memory held by all networking of the process"};
constinit NetStat StatMemStoreBytes{
    "net.mem.store_bytes",
    NetStatKind::Gauge,
    NetStatScope::Host,
    NetStatDetailed,
    NetStatUnit::Bytes,
    "Memory of the quantized states of replicated objects and of the lists that read them"};
constinit NetStat StatMemConnectionBytes{
    "net.mem.connection_bytes", NetStatKind::Gauge,
    NetStatScope::Host,         NetStatDetailed,
    NetStatUnit::Bytes,         "Memory of the tables every connection keeps about the objects"};
constinit NetStat StatInitialSyncLevelsMs{
    "net.session.initial_sync.levels_ms",
    NetStatKind::Histogram,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Milliseconds,
    "Time from a player entering the world until its levels were known"};
constinit NetStat StatInitialSyncMs{
    "net.session.initial_sync.sync_ms",
    NetStatKind::Histogram,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Milliseconds,
    "Time from then until the objects a player needs to start had arrived"};
constinit NetStat StatInitialSyncBytes{
    "net.session.initial_sync.bytes",
    NetStatKind::Histogram,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Bytes,
    "Bytes sent to a player from entering the world until it started"};
constinit NetStat StatInitialSyncObjects{"net.session.initial_sync.objects",
                                         NetStatKind::Histogram,
                                         NetStatScope::Host,
                                         NetStatAlways,
                                         NetStatUnit::Count,
                                         "Objects a player waited for once its levels were known"};
constinit NetStat StatInitialSyncBlocked{"net.session.initial_sync.blocked",
                                         NetStatKind::Counter,
                                         NetStatScope::Host,
                                         NetStatAlways,
                                         NetStatUnit::Count,
                                         "Objects too large to send that players started without"};
constinit NetStat StatInitialSyncTimeouts{"net.session.initial_sync.timeouts",
                                          NetStatKind::Counter,
                                          NetStatScope::Host,
                                          NetStatAlways,
                                          NetStatUnit::Count,
                                          "Players removed because they did not start in time"};
constinit NetStat StatPriorityStarved{
    "net.priority.starved",
    NetStatKind::Gauge,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "Objects that waited longer than net.priority.starve_ticks to be sent, as of the last packet"};
constinit NetStat StatInterestCellMoves{
    "net.interest.cell_moves", NetStatKind::Counter,
    NetStatScope::Host,        NetStatAlways,
    NetStatUnit::Count,        "Groups of objects that moved to another grid cell"};
constinit NetStat StatInterestCandidates{
    "net.interest.candidates", NetStatKind::Counter,
    NetStatScope::Host,        NetStatAlways,
    NetStatUnit::Count,        "Distances measured between a view and a group of objects"};
constinit NetStat StatInterestInstant{
    "net.interest.instant", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,          NetStatUnit::Count,   "Groups judged against every connection at once"};
constinit NetStat StatInterestInstantDeferred{
    "net.interest.instant_deferred",
    NetStatKind::Counter,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "Groups left to the next full judgement because too many changed at once"};
constinit NetStat StatInterestFull{"net.interest.full", NetStatKind::Counter,
                                   NetStatScope::Host,  NetStatAlways,
                                   NetStatUnit::Count,  "Full judgements of a connection"};
constinit NetStat StatInterestFullForced{
    "net.interest.full_forced",
    NetStatKind::Counter,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "Full judgements made early because too many groups changed at once"};
constinit NetStat StatInterestEverywhere{
    "net.interest.everywhere", NetStatKind::Gauge,
    NetStatScope::Host,        NetStatAlways,
    NetStatUnit::Count,        "Groups in reach of everyone because their location is unknown"};
constinit NetStat StatInterestScopeSize{
    "net.interest.scope_size", NetStatKind::Gauge,
    NetStatScope::Connection,  NetStatAlways,
    NetStatUnit::Count,        "Objects this connection receives"};
constinit NetStat StatInterestLeavePending{
    "net.interest.leave_pending",
    NetStatKind::Gauge,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "Objects this connection keeps only until net.interest.leave_delay_ms passes"};
constinit NetStat StatInterestEntered{
    "net.interest.entered",
    NetStatKind::Counter,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "Objects that came into scope after the connection and the object had settled"};
constinit NetStat StatInterestLeft{
    "net.interest.left", NetStatKind::Counter, NetStatScope::Connection,
    NetStatAlways,       NetStatUnit::Count,   "Objects that went out of scope without ending"};
constinit NetStat StatPriorityUnsentPasses{
    "net.priority.unsent_passes",
    NetStatKind::Gauge,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "Ticks since objects were last ordered for sending; above 0 the next three are old"};
constinit NetStat StatPriorityPending{
    "net.priority.pending",
    NetStatKind::Gauge,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "Objects whose turn it was when objects were last ordered for sending"};
constinit NetStat StatPriorityMaxWait{
    "net.priority.max_wait_ticks",
    NetStatKind::Gauge,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "Longest wait of an object, in ticks, when objects were last ordered for sending"};
constinit NetStat StatPriorityDeferred{
    "net.priority.deferred",
    NetStatKind::Counter,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "Packets that began with an object that did not fit the packet before"};
constinit NetStat StatLodSkipped{
    "net.lod.skipped",        NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Objects passed over in a tick because of their send interval"};
constinit NetStat StatClockMargin{
    "net.clock.margin",
    NetStatKind::Gauge,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "Ticks the input of a client waits on the server; below 0 it arrives late"};
constinit NetStat StatClockScale{
    "net.clock.scale",        NetStatKind::Gauge,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "How fast a client runs its fixed steps to stay ahead of the server"};
constinit NetStat StatClockJumps{
    "net.clock.jumps",        NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Times a client jumped ahead because its input stayed late"};
constinit NetStat StatClockJumpedTicks{
    "net.clock.jumped_ticks", NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Ticks a client passed over in those jumps"};
constinit NetStat StatClockRestarts{
    "net.clock.restarts",     NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Times a client was so far behind that it placed its tick anew"};
constinit NetStat StatClockHolds{
    "net.clock.holds",
    NetStatKind::Counter,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "Times a client stopped its fixed steps because it was too far ahead"};
constinit NetStat StatInputMissed{
    "net.input.missed",       NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Server ticks that ran without the input of this client"};
constinit NetStat StatInputGaps{
    "net.input.gaps",         NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Those of them for which a newer input had already arrived"};
constinit NetStat StatInputLate{
    "net.input.late",         NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Inputs that arrived after the server had run their tick"};
constinit NetStat StatInputTooEarly{
    "net.input.too_early",    NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Inputs dropped because they were too far ahead of the server"};
constinit NetStat StatInputRepeated{
    "net.input.repeated",     NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Object inputs the server replaced with the previous ones"};
constinit NetStat StatInputNeutral{
    "net.input.neutral",      NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Object inputs the server had nothing for, so the object ran idle"};
constinit NetStat StatInputLateEdges{
    "net.input.late_edges",   NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Presses that arrived late and were used in a later tick"};
constinit NetStat StatInputLostEdges{
    "net.input.lost_edges", NetStatKind::Counter, NetStatScope::Connection,
    NetStatAlways,          NetStatUnit::Count,   "Presses that arrived too late to be used"};

constinit NetStat StatPredictMatched{
    "net.predict.matched",    NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "States of the server that agreed with the prediction of a client"};
constinit NetStat StatPredictCorrections{
    "net.predict.corrections",
    NetStatKind::Counter,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "States of the server that differed from the prediction of a client"};
constinit NetStat StatPredictResimTicks{
    "net.predict.resim_ticks", NetStatKind::Counter,
    NetStatScope::Connection,  NetStatAlways,
    NetStatUnit::Count,        "Ticks a client ran again to correct its prediction"};
constinit NetStat StatPredictSnaps{
    "net.predict.snaps",
    NetStatKind::Counter,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "Times a client went on from the state of the server without running ticks again"};
constinit NetStat StatPredictSkipped{
    "net.predict.skipped",
    NetStatKind::Counter,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "States a client did not check because a correction had taken too long"};
constinit NetStat StatPredictIncomplete{
    "net.predict.incomplete",
    NetStatKind::Counter,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "States a client could not check because parts of them had not arrived"};

Result<void> TryRegisterNetGameStats() noexcept {
    NetStat* const stats[] = {
        &StatTickMeasuredHz,      &StatTickDurationMs,       &StatTickDropped,
        &StatTickOverrun,         &StatInitialSyncLevelsMs,  &StatInitialSyncMs,
        &StatInitialSyncBytes,    &StatInitialSyncObjects,   &StatInitialSyncBlocked,
        &StatInitialSyncTimeouts, &StatPriorityStarved,      &StatInterestCellMoves,
        &StatInterestCandidates,  &StatInterestInstant,      &StatInterestInstantDeferred,
        &StatInterestFull,        &StatInterestFullForced,   &StatInterestEverywhere,
        &StatInterestScopeSize,   &StatInterestLeavePending, &StatInterestEntered,
        &StatInterestLeft,        &StatPriorityUnsentPasses, &StatPriorityPending,
        &StatPriorityMaxWait,     &StatPriorityDeferred,     &StatLodSkipped,
        &StatTickNetworkMs,       &StatTickWriteLongestMs,   &StatMemTickAllocs,
        &StatMemTotalBytes,       &StatMemStoreBytes,        &StatMemConnectionBytes,
        &StatTickJudgeWorkMs,     &StatTickWriteWorkMs,      &StatTickWorkers,
        &StatTickCaptureWorkMs,   &StatTickRepaired,         &StatTickApplyWorkMs,
        &StatTickPrepareWorkMs,   &StatClockMargin,          &StatClockScale,
        &StatClockJumps,          &StatClockJumpedTicks,     &StatClockRestarts,
        &StatClockHolds,          &StatInputMissed,          &StatInputGaps,
        &StatInputLate,           &StatInputTooEarly,        &StatInputRepeated,
        &StatInputNeutral,        &StatInputLateEdges,       &StatInputLostEdges,
        &StatPredictMatched,      &StatPredictCorrections,   &StatPredictResimTicks,
        &StatPredictSnaps,        &StatPredictSkipped,       &StatPredictIncomplete};
    if (auto registered = NetStatRegistry::TryRegister(Span<NetStat* const>(stats)); !registered) {
        return registered;
    }

    NetStat* stages[NetStageCount];
    for (usize index = 0; index < NetStageCount; ++index) {
        stages[index] = &StatTickStageMs[index];
    }

    return NetStatRegistry::TryRegister(Span<NetStat* const>(stages));
}

} // namespace rocks::net
