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

Result<void> TryRegisterNetGameStats() noexcept {
    NetStat* const stats[] = {
        &StatTickMeasuredHz,      &StatTickDurationMs,      &StatTickDropped,
        &StatTickOverrun,         &StatInitialSyncLevelsMs, &StatInitialSyncMs,
        &StatInitialSyncBytes,    &StatInitialSyncObjects,  &StatInitialSyncBlocked,
        &StatInitialSyncTimeouts, &StatPriorityStarved};
    return NetStatRegistry::TryRegister(Span<NetStat* const>(stats));
}

} // namespace rocks::net
