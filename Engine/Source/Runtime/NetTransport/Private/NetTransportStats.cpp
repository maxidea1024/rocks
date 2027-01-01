#include <NetTransport/NetTransportStats.h>

#include <Core/Assert.h>
#include <NetBase/NetStatRegistry.h>
#include <NetSocket/NetSocketStats.h>
#include <Platform/Fatal.h>

namespace rocks::net {

constinit NetStat StatHandshakeHello{"net.handshake.hello", NetStatKind::Counter,
                                     NetStatScope::Host,    NetStatAlways,
                                     NetStatUnit::Count,    "Hello datagrams with a valid format"};
constinit NetStat StatHandshakeCookieSent{"net.handshake.cookie_sent", NetStatKind::Counter,
                                          NetStatScope::Host,          NetStatAlways,
                                          NetStatUnit::Count,          "Cookie replies sent"};
constinit NetStat StatHandshakeCookieForced{
    "net.handshake.cookie_forced",
    NetStatKind::Counter,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "Cookies demanded from an address prefix that sent too many Hellos"};
constinit NetStat StatHandshakeWelcome{
    "net.handshake.welcome", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,           NetStatUnit::Count,   "Welcome datagrams sent, repeats included"};
constinit NetStat StatHandshakeCompleted{
    "net.handshake.completed", NetStatKind::Counter,
    NetStatScope::Host,        NetStatAlways,
    NetStatUnit::Count,        "Handshakes that became connections"};
constinit NetStat StatHandshakeDroppedRate{
    "net.handshake.dropped.rate", NetStatKind::Counter,
    NetStatScope::Host,           NetStatAlways,
    NetStatUnit::Count,           "Hellos dropped by a rate limit"};
constinit NetStat StatHandshakeDroppedFormat{"net.handshake.dropped.format",
                                             NetStatKind::Counter,
                                             NetStatScope::Host,
                                             NetStatAlways,
                                             NetStatUnit::Count,
                                             "Handshake datagrams with an invalid format"};
constinit NetStat StatHandshakeDroppedHalfOpenFull{
    "net.handshake.dropped.half_open_full",
    NetStatKind::Counter,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "Hellos dropped because the half-open table was full"};
constinit NetStat StatHandshakeDroppedFull{
    "net.handshake.dropped.full", NetStatKind::Counter,
    NetStatScope::Host,           NetStatAlways,
    NetStatUnit::Count,           "Connections refused because the endpoint is full"};
constinit NetStat StatHandshakeDroppedAddress{
    "net.handshake.dropped.address",
    NetStatKind::Counter,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "Repeated Hello messages that came from another address"};
constinit NetStat StatHandshakeDroppedBadKey{
    "net.handshake.dropped.bad_key",
    NetStatKind::Counter,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "Handshake messages that failed authentication or named an unknown key"};
constinit NetStat StatHandshakeTimeMs{
    "net.handshake.time_ms",   NetStatKind::Histogram,
    NetStatScope::Host,        NetStatAlways,
    NetStatUnit::Milliseconds, "Time from the first Hello to the open connection"};
constinit NetStat StatSocketUnknownType{
    "net.socket.unknown_type", NetStatKind::Counter,
    NetStatScope::Lane,        NetStatAlways,
    NetStatUnit::Count,        "Datagrams of an unknown kind or length"};
constinit NetStat StatSocketUnknownIndex{
    "net.socket.unknown_index", NetStatKind::Counter,
    NetStatScope::Lane,         NetStatAlways,
    NetStatUnit::Count,         "Transport datagrams for no known connection"};
constinit NetStat StatSocketRecvQueueFull{
    "net.socket.recv_queue_full", NetStatKind::Counter,
    NetStatScope::Lane,           NetStatAlways,
    NetStatUnit::Count,           "Times the receive lane stopped because its queue was full"};
constinit NetStat StatSocketLaneBusy{
    "net.socket.lane_busy_ns", NetStatKind::Counter,
    NetStatScope::Lane,        NetStatAlways,
    NetStatUnit::Nanoseconds,  "Time the receive thread spent reading and sending keep-alives"};
constinit NetStat StatSocketLanePings{
    "net.socket.lane_pings", NetStatKind::Counter,
    NetStatScope::Lane,      NetStatAlways,
    NetStatUnit::Count,      "Pings the receive lane sent while the game thread was stalled"};
constinit NetStat StatSocketSendDropped{
    "net.socket.send_dropped", NetStatKind::Counter,
    NetStatScope::Lane,        NetStatAlways,
    NetStatUnit::Count,        "Datagrams dropped because the send backlog was full"};
constinit NetStat StatCryptoSealNs{"net.crypto.seal_ns",     NetStatKind::Histogram,
                                   NetStatScope::Lane,       NetStatDetailed,
                                   NetStatUnit::Nanoseconds, "Time to seal one packet (sampled)"};
constinit NetStat StatCryptoOpenNs{"net.crypto.open_ns",     NetStatKind::Histogram,
                                   NetStatScope::Lane,       NetStatDetailed,
                                   NetStatUnit::Nanoseconds, "Time to open one packet (sampled)"};
constinit NetStat StatCryptoOpenFailed{
    "net.crypto.open_failed", NetStatKind::Counter,
    NetStatScope::Lane,       NetStatAlways,
    NetStatUnit::Count,       "Packets that failed authentication"};
constinit NetStat StatCryptoReplayRejected{
    "net.crypto.replay_rejected", NetStatKind::Counter,
    NetStatScope::Lane,           NetStatAlways,
    NetStatUnit::Count,           "Packets rejected as repeated or too old"};
constinit NetStat StatPacketSent{"net.packet.sent", NetStatKind::Counter, NetStatScope::Connection,
                                 NetStatAlways,     NetStatUnit::Count,   "Packets sent"};
constinit NetStat StatPacketRecv{"net.packet.recv",        NetStatKind::Counter,
                                 NetStatScope::Connection, NetStatAlways,
                                 NetStatUnit::Count,       "Packets received and opened"};
constinit NetStat StatPacketSentBytes{"net.packet.sent_bytes",  NetStatKind::Counter,
                                      NetStatScope::Connection, NetStatAlways,
                                      NetStatUnit::Bytes,       "Datagram bytes sent"};
constinit NetStat StatPacketRecvBytes{
    "net.packet.recv_bytes", NetStatKind::Counter, NetStatScope::Connection,
    NetStatAlways,           NetStatUnit::Bytes,   "Datagram bytes received and opened"};
constinit NetStat StatPacketLost{"net.packet.lost",        NetStatKind::Counter,
                                 NetStatScope::Connection, NetStatAlways,
                                 NetStatUnit::Count,       "Sent packets declared lost"};
constinit NetStat StatPacketLate{
    "net.packet.late",
    NetStatKind::Counter,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "Received packets dropped for arriving after a newer one was processed"};
constinit NetStat StatPacketDuplicate{
    "net.packet.duplicate",   NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Received packets rejected as repeated or too old"};
constinit NetStat StatPacketAckUnknown{
    "net.packet.ack_unknown", NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Acknowledgements of packets already declared lost"};
constinit NetStat StatPacketRecordPoolFull{
    "net.packet.record_pool_full",
    NetStatKind::Counter,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "Send passes stopped because the send records were full"};
constinit NetStat StatPacketSize{"net.packet.size",        NetStatKind::Histogram,
                                 NetStatScope::Connection, NetStatAlways,
                                 NetStatUnit::Bytes,       "Datagram size of sent packets"};
constinit NetStat StatPacketPerTick{"net.packet.per_tick",    NetStatKind::Histogram,
                                    NetStatScope::Connection, NetStatAlways,
                                    NetStatUnit::Count,       "Packets sent per send pass"};
constinit NetStat StatConnRttMs{"net.conn.rtt_ms",         NetStatKind::Gauge,
                                NetStatScope::Connection,  NetStatAlways,
                                NetStatUnit::Milliseconds, "Smoothed round trip time"};
constinit NetStat StatConnRttVarMs{"net.conn.rtt_var_ms",     NetStatKind::Gauge,
                                   NetStatScope::Connection,  NetStatAlways,
                                   NetStatUnit::Milliseconds, "Round trip time variation"};
constinit NetStat StatConnRttMinMs{"net.conn.rtt_min_ms",     NetStatKind::Gauge,
                                   NetStatScope::Connection,  NetStatAlways,
                                   NetStatUnit::Milliseconds, "Smallest recent round trip time"};
constinit NetStat StatConnLossPct{"net.conn.loss_pct",      NetStatKind::Gauge,
                                  NetStatScope::Connection, NetStatAlways,
                                  NetStatUnit::Percent,     "Packet loss over the last second"};
constinit NetStat StatConnLossLongPct{
    "net.conn.loss_long_pct", NetStatKind::Gauge,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Percent,     "Packet loss over the last ten seconds"};
constinit NetStat StatConnAckDelayMs{
    "net.conn.ack_delay_ms",   NetStatKind::Gauge,
    NetStatScope::Connection,  NetStatAlways,
    NetStatUnit::Milliseconds, "Delay the peer reported in its last acknowledgement"};
constinit NetStat StatConnViolations{"net.conn.violations",    NetStatKind::Counter,
                                     NetStatScope::Connection, NetStatAlways,
                                     NetStatUnit::Count,       "Packets that broke the protocol"};
constinit NetStat StatConnOpenFailed{
    "net.conn.open_failed",   NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Packets for this connection that failed authentication"};
constinit NetStat StatConnRecvLimitDropped{
    "net.conn.recv_limit_dropped",
    NetStatKind::Counter,
    NetStatScope::Connection,
    NetStatAlways,
    NetStatUnit::Count,
    "Packets dropped by the receive limit of the connection"};
constinit NetStat StatConnRecvQueueFull{
    "net.conn.recv_queue_full", NetStatKind::Counter,
    NetStatScope::Connection,   NetStatAlways,
    NetStatUnit::Count,         "Packets dropped because the receive queue was full"};
constinit NetStat StatConnRecvRetried{
    "net.conn.recv_retried",  NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Packets left unacknowledged because they could not be taken yet"};
constinit NetStat StatConnUnstableSeconds{
    "net.conn.unstable_seconds", NetStatKind::Counter,
    NetStatScope::Connection,    NetStatAlways,
    NetStatUnit::Seconds,        "Whole seconds without a received packet"};
constinit NetStat StatReliableSent{
    "net.reliable.sent",      NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Reliable message fragments sent for the first time"};
constinit NetStat StatReliableResent{
    "net.reliable.resent",    NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Reliable message fragments sent again after a loss"};
constinit NetStat StatReliableDelivered{
    "net.reliable.delivered", NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Count,       "Reliable messages received and handed over in order"};
constinit NetStat StatReliableQueuedBytes{
    "net.reliable.queued_bytes", NetStatKind::Gauge,
    NetStatScope::Connection,    NetStatAlways,
    NetStatUnit::Bytes,          "Reliable message bytes waiting or unacknowledged"};
constinit NetStat StatReliableWindowFull{
    "net.reliable.window_full", NetStatKind::Counter,
    NetStatScope::Connection,   NetStatAlways,
    NetStatUnit::Count,         "Send passes with messages held back by the window"};
constinit NetStat StatReliableReorderDepth{
    "net.reliable.reorder_depth", NetStatKind::Gauge,
    NetStatScope::Connection,     NetStatAlways,
    NetStatUnit::Count,           "Received messages waiting for an earlier one"};
constinit NetStat StatRateCurrent{"net.rate.current",       NetStatKind::Gauge,
                                  NetStatScope::Connection, NetStatAlways,
                                  NetStatUnit::Bytes,       "Send rate limit in bytes per second"};
constinit NetStat StatRateAdjustDown{
    "net.rate.adjust_down", NetStatKind::Counter, NetStatScope::Connection,
    NetStatAlways,          NetStatUnit::Count,   "Times loss or delay lowered the send rate"};
constinit NetStat StatRateAdjustUp{
    "net.rate.adjust_up", NetStatKind::Counter, NetStatScope::Connection,
    NetStatAlways,        NetStatUnit::Count,   "Times the send rate was raised again"};
constinit NetStat StatBudgetUsedBytes{
    "net.budget.used_bytes",  NetStatKind::Counter,
    NetStatScope::Connection, NetStatAlways,
    NetStatUnit::Bytes,       "Bytes charged to the send budget, IP and UDP headers included"};
constinit NetStat StatBudgetDeferredBytes{
    "net.budget.deferred_bytes", NetStatKind::Counter,
    NetStatScope::Connection,    NetStatAlways,
    NetStatUnit::Bytes,          "Reliable bytes held back per send pass by the budget"};
constinit NetStat StatBudgetExhaustedTicks{
    "net.budget.exhausted_ticks", NetStatKind::Counter,
    NetStatScope::Connection,     NetStatAlways,
    NetStatUnit::Count,           "Send passes that ended with an exhausted budget"};
constinit NetStat StatPathMigrated{
    "net.path.migrated", NetStatKind::Counter, NetStatScope::Connection,
    NetStatAlways,       NetStatUnit::Count,   "Times the peer moved to another address"};
constinit NetStat StatPathProbeFailed{
    "net.path.probe_failed", NetStatKind::Counter, NetStatScope::Connection,
    NetStatAlways,           NetStatUnit::Count,   "Address checks that were not answered"};

namespace {

constexpr usize FrameStatCount = NetFrameKindCount - 1;

// Padding을 뺀 종류 순서다.
constinit NetStat FrameBytesStats[FrameStatCount] = {
    {"net.frame.ack.bytes", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Bytes, "Bytes of sent Ack frames"},
    {"net.frame.open.bytes", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Bytes, "Bytes of sent Open frames"},
    {"net.frame.close.bytes", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Bytes, "Bytes of sent Close frames"},
    {"net.frame.ping.bytes", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Bytes, "Bytes of sent Ping frames"},
    {"net.frame.pong.bytes", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Bytes, "Bytes of sent Pong frames"},
    {"net.frame.message.bytes", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Bytes, "Bytes of sent Message frames"},
    {"net.frame.state.bytes", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Bytes, "Bytes of sent State frames"},
    {"net.frame.input.bytes", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Bytes, "Bytes of sent Input frames"},
    {"net.frame.clock.bytes", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Bytes, "Bytes of sent Clock frames"},
    {"net.frame.datagram.bytes", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Bytes, "Bytes of sent Datagram frames"},
    {"net.frame.tokens.bytes", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Bytes, "Bytes of sent Tokens frames"},
    {"net.frame.debug.bytes", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Bytes, "Bytes of sent Debug frames"},
    {"net.frame.rpc.bytes", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Bytes, "Bytes of sent Rpc frames"},
};

constinit NetStat FrameCountStats[FrameStatCount] = {
    {"net.frame.ack.count", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Count, "Sent Ack frames"},
    {"net.frame.open.count", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Count, "Sent Open frames"},
    {"net.frame.close.count", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Count, "Sent Close frames"},
    {"net.frame.ping.count", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Count, "Sent Ping frames"},
    {"net.frame.pong.count", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Count, "Sent Pong frames"},
    {"net.frame.message.count", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Count, "Sent Message frames"},
    {"net.frame.state.count", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Count, "Sent State frames"},
    {"net.frame.input.count", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Count, "Sent Input frames"},
    {"net.frame.clock.count", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Count, "Sent Clock frames"},
    {"net.frame.datagram.count", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Count, "Sent Datagram frames"},
    {"net.frame.tokens.count", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Count, "Sent Tokens frames"},
    {"net.frame.debug.count", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Count, "Sent Debug frames"},
    {"net.frame.rpc.count", NetStatKind::Counter, NetStatScope::Connection, NetStatDetailed,
     NetStatUnit::Count, "Sent Rpc frames"},
};

usize FrameStatIndex(NetFrameKind kind) noexcept {
    const usize index = static_cast<usize>(kind) - 1;
    if (index >= FrameStatCount) {
        platform::Fatal("NetTransport: no statistics for this frame kind");
    }

    return index;
}

} // namespace

const NetStat& NetFrameBytesStat(NetFrameKind kind) noexcept {
    return FrameBytesStats[FrameStatIndex(kind)];
}

const NetStat& NetFrameCountStat(NetFrameKind kind) noexcept {
    return FrameCountStats[FrameStatIndex(kind)];
}

Result<void> TryRegisterNetTransportStats() noexcept {
    if (auto sockets = TryRegisterNetSocketStats(); !sockets) {
        return sockets;
    }

    NetStat* const stats[] = {&StatHandshakeHello,
                              &StatHandshakeCookieSent,
                              &StatHandshakeCookieForced,
                              &StatHandshakeWelcome,
                              &StatHandshakeCompleted,
                              &StatHandshakeDroppedRate,
                              &StatHandshakeDroppedFormat,
                              &StatHandshakeDroppedHalfOpenFull,
                              &StatHandshakeDroppedBadKey,
                              &StatHandshakeDroppedAddress,
                              &StatHandshakeDroppedFull,
                              &StatHandshakeTimeMs,
                              &StatSocketUnknownType,
                              &StatSocketUnknownIndex,
                              &StatSocketRecvQueueFull,
                              &StatSocketLanePings,
                              &StatSocketLaneBusy,
                              &StatSocketSendDropped,
                              &StatCryptoSealNs,
                              &StatCryptoOpenNs,
                              &StatCryptoOpenFailed,
                              &StatCryptoReplayRejected,
                              &StatPacketSent,
                              &StatPacketRecv,
                              &StatPacketSentBytes,
                              &StatPacketRecvBytes,
                              &StatPacketLost,
                              &StatPacketLate,
                              &StatPacketDuplicate,
                              &StatPacketAckUnknown,
                              &StatPacketRecordPoolFull,
                              &StatPacketSize,
                              &StatPacketPerTick,
                              &StatConnRttMs,
                              &StatConnRttVarMs,
                              &StatConnRttMinMs,
                              &StatConnLossPct,
                              &StatConnLossLongPct,
                              &StatConnAckDelayMs,
                              &StatConnViolations,
                              &StatConnOpenFailed,
                              &StatConnRecvLimitDropped,
                              &StatConnRecvQueueFull,
                              &StatConnRecvRetried,
                              &StatConnUnstableSeconds,
                              &StatReliableSent,
                              &StatReliableResent,
                              &StatReliableDelivered,
                              &StatReliableQueuedBytes,
                              &StatReliableWindowFull,
                              &StatReliableReorderDepth,
                              &StatRateCurrent,
                              &StatRateAdjustDown,
                              &StatRateAdjustUp,
                              &StatBudgetUsedBytes,
                              &StatBudgetDeferredBytes,
                              &StatBudgetExhaustedTicks,
                              &StatPathMigrated,
                              &StatPathProbeFailed};
    if (auto registered = NetStatRegistry::TryRegister(Span<NetStat* const>(stats)); !registered) {
        return registered;
    }

    NetStat* frames[FrameStatCount * 2] = {};
    for (usize index = 0; index < FrameStatCount; ++index) {
        frames[index] = &FrameBytesStats[index];
        frames[FrameStatCount + index] = &FrameCountStats[index];
    }

    return NetStatRegistry::TryRegister(Span<NetStat* const>(frames));
}

} // namespace rocks::net
