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
        &StatPriorityMaxWait,     &StatPriorityDeferred,     &StatLodSkipped};
    return NetStatRegistry::TryRegister(Span<NetStat* const>(stats));
}

} // namespace rocks::net
