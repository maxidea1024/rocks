#include <NetSession/NetSessionStats.h>

#include <NetBase/NetStatRegistry.h>
#include <Platform/Fatal.h>

namespace rocks::net {

constinit NetStat StatSessionJoinAccepted{
    "net.session.join.accepted", NetStatKind::Counter,
    NetStatScope::Host,          NetStatAlways,
    NetStatUnit::Count,          "Players accepted into the session"};
constinit NetStat StatSessionJoinPending{
    "net.session.join.pending", NetStatKind::Gauge,
    NetStatScope::Host,         NetStatAlways,
    NetStatUnit::Count,         "Connections that have not asked to join yet"};
constinit NetStat StatSessionJoinPendingTimeout{
    "net.session.join.pending_timeout",
    NetStatKind::Counter,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "Connections closed because they did not ask to join in time"};
constinit NetStat StatSessionJoinAuthMs{"net.session.join.auth_ms", NetStatKind::Histogram,
                                        NetStatScope::Host,         NetStatAlways,
                                        NetStatUnit::Milliseconds,  "Time to verify a player"};
constinit NetStat StatSessionJoinTimeMs{
    "net.session.join.time_ms", NetStatKind::Histogram,
    NetStatScope::Host,         NetStatAlways,
    NetStatUnit::Milliseconds,  "Time from the open connection to the accepted player"};
constinit NetStat StatSessionPlayers{
    "net.session.players", NetStatKind::Gauge, NetStatScope::Host,
    NetStatAlways,         NetStatUnit::Count, "Players in the session or being verified"};
constinit NetStat StatSessionClosedByPeer{
    "net.session.close.by_peer", NetStatKind::Counter,           NetStatScope::Host, NetStatAlways,
    NetStatUnit::Count,          "Connections the client closed"};
constinit NetStat StatQueryRecv{"net.query.recv",   NetStatKind::Counter,
                                NetStatScope::Host, NetStatAlways,
                                NetStatUnit::Count, "Server status queries received"};
constinit NetStat StatQueryAnswered{"net.query.answered", NetStatKind::Counter,
                                    NetStatScope::Host,   NetStatAlways,
                                    NetStatUnit::Count,   "Server status queries answered"};
constinit NetStat StatQueryLimited{
    "net.query.limited", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,       NetStatUnit::Count,   "Server status queries dropped by the rate limits"};

namespace {

// None을 뺀 사유다. 값 1이 첫 칸이다.
constexpr usize SessionReasonCount = NetCloseReasonCount - 1;

constinit NetStat RejectedStats[SessionReasonCount] = {
    {"net.session.join.rejected.quit", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Players rejected: quit"},
    {"net.session.join.rejected.timeout", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Players rejected: timeout"},
    {"net.session.join.rejected.protocol_mismatch", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Players rejected: protocol mismatch"},
    {"net.session.join.rejected.schema_mismatch", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Players rejected: schema mismatch"},
    {"net.session.join.rejected.content_mismatch", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Players rejected: content mismatch"},
    {"net.session.join.rejected.auth_failed", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Players rejected: auth failed"},
    {"net.session.join.rejected.auth_timeout", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Players rejected: auth timeout"},
    {"net.session.join.rejected.server_full", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Players rejected: server full"},
    {"net.session.join.rejected.rejected", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Players rejected: rejected"},
    {"net.session.join.rejected.kicked", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Players rejected: kicked"},
    {"net.session.join.rejected.banned", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Players rejected: banned"},
    {"net.session.join.rejected.protocol_violation", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Players rejected: protocol violation"},
    {"net.session.join.rejected.flood", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Players rejected: flood"},
    {"net.session.join.rejected.reliable_overflow", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Players rejected: reliable overflow"},
    {"net.session.join.rejected.rpc_validation_failed", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Players rejected: rpc validation failed"},
    {"net.session.join.rejected.rpc_flood", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Players rejected: rpc flood"},
    {"net.session.join.rejected.server_shutdown", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Players rejected: server shutdown"},
    {"net.session.join.rejected.travel", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Players rejected: travel"},
    {"net.session.join.rejected.path_lost", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Players rejected: path lost"},
    {"net.session.join.rejected.superseded", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Players rejected: superseded"},
    {"net.session.join.rejected.internal_error", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Players rejected: internal error"},
    {"net.session.join.rejected.join_timeout", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Players rejected: join timeout"},
    {"net.session.join.rejected.start_timeout", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Players rejected: start timeout"},
};

constinit NetStat ClosedStats[SessionReasonCount] = {
    {"net.session.close.quit", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: quit"},
    {"net.session.close.timeout", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: timeout"},
    {"net.session.close.protocol_mismatch", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: protocol mismatch"},
    {"net.session.close.schema_mismatch", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: schema mismatch"},
    {"net.session.close.content_mismatch", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: content mismatch"},
    {"net.session.close.auth_failed", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: auth failed"},
    {"net.session.close.auth_timeout", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: auth timeout"},
    {"net.session.close.server_full", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: server full"},
    {"net.session.close.rejected", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: rejected"},
    {"net.session.close.kicked", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: kicked"},
    {"net.session.close.banned", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: banned"},
    {"net.session.close.protocol_violation", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Connections closed: protocol violation"},
    {"net.session.close.flood", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: flood"},
    {"net.session.close.reliable_overflow", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: reliable overflow"},
    {"net.session.close.rpc_validation_failed", NetStatKind::Counter, NetStatScope::Host,
     NetStatAlways, NetStatUnit::Count, "Connections closed: rpc validation failed"},
    {"net.session.close.rpc_flood", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: rpc flood"},
    {"net.session.close.server_shutdown", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: server shutdown"},
    {"net.session.close.travel", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: travel"},
    {"net.session.close.path_lost", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: path lost"},
    {"net.session.close.superseded", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: superseded"},
    {"net.session.close.internal_error", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: internal error"},
    {"net.session.close.join_timeout", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: join timeout"},
    {"net.session.close.start_timeout", NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
     NetStatUnit::Count, "Connections closed: start timeout"},
};

usize SessionReasonIndex(NetCloseReason reason) noexcept {
    const usize value = static_cast<usize>(reason);
    if (value == 0 || value > SessionReasonCount) {
        platform::Fatal("NetSession: no statistics for this close reason");
    }

    return value - 1;
}

} // namespace

const NetStat& NetSessionRejectedStat(NetCloseReason reason) noexcept {
    return RejectedStats[SessionReasonIndex(reason)];
}

const NetStat& NetSessionClosedStat(NetCloseReason reason) noexcept {
    return ClosedStats[SessionReasonIndex(reason)];
}

Result<void> TryRegisterNetSessionStats() noexcept {
    NetStat* const stats[] = {
        &StatSessionJoinAccepted, &StatSessionJoinPending, &StatSessionJoinPendingTimeout,
        &StatSessionJoinAuthMs,   &StatSessionJoinTimeMs,  &StatSessionPlayers,
        &StatQueryRecv,           &StatQueryAnswered,      &StatQueryLimited,
        &StatSessionClosedByPeer};
    if (auto registered = NetStatRegistry::TryRegister(Span<NetStat* const>(stats)); !registered) {
        return registered;
    }

    NetStat* reasons[SessionReasonCount * 2] = {};
    for (usize index = 0; index < SessionReasonCount; ++index) {
        reasons[index] = &RejectedStats[index];
        reasons[SessionReasonCount + index] = &ClosedStats[index];
    }

    return NetStatRegistry::TryRegister(Span<NetStat* const>(reasons));
}

} // namespace rocks::net
