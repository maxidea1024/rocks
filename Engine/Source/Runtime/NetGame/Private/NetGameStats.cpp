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

Result<void> TryRegisterNetGameStats() noexcept {
    NetStat* const stats[] = {&StatTickMeasuredHz, &StatTickDurationMs, &StatTickDropped,
                              &StatTickOverrun};
    return NetStatRegistry::TryRegister(Span<NetStat* const>(stats));
}

} // namespace rocks::net
