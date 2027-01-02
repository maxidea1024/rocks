#include <NetSocket/NetSocketStats.h>

#include <NetBase/NetStatRegistry.h>

namespace rocks::net {

constinit NetStat StatSocketRecvDatagrams{
    "net.socket.recv_datagrams", NetStatKind::Counter,         NetStatScope::Lane, NetStatAlways,
    NetStatUnit::Count,          "Datagrams read from sockets"};
constinit NetStat StatSocketRecvBytes{"net.socket.recv_bytes", NetStatKind::Counter,
                                      NetStatScope::Lane,      NetStatAlways,
                                      NetStatUnit::Bytes,      "UDP payload bytes received"};
constinit NetStat StatSocketSentDatagrams{
    "net.socket.sent_datagrams", NetStatKind::Counter,          NetStatScope::Lane, NetStatAlways,
    NetStatUnit::Count,          "Datagrams accepted by the OS"};
constinit NetStat StatSocketSentBytes{"net.socket.sent_bytes", NetStatKind::Counter,
                                      NetStatScope::Lane,      NetStatAlways,
                                      NetStatUnit::Bytes,      "UDP payload bytes sent"};
constinit NetStat StatSocketRecvWireBytes{
    "net.socket.recv_wire_bytes", NetStatKind::Counter,
    NetStatScope::Lane,           NetStatAlways,
    NetStatUnit::Bytes,           "Received bytes including IP and UDP headers"};
constinit NetStat StatSocketSentWireBytes{
    "net.socket.sent_wire_bytes", NetStatKind::Counter,
    NetStatScope::Lane,           NetStatAlways,
    NetStatUnit::Bytes,           "Sent bytes including IP and UDP headers"};
constinit NetStat StatSocketSendBlocked{
    "net.socket.send_blocked", NetStatKind::Counter,
    NetStatScope::Lane,        NetStatAlways,
    NetStatUnit::Count,        "Send calls stopped by a full socket buffer"};
constinit NetStat StatSocketSendFailed{
    "net.socket.send_failed", NetStatKind::Counter,
    NetStatScope::Lane,       NetStatAlways,
    NetStatUnit::Count,       "Datagrams the OS refused to send (unreachable, too long)"};
constinit NetStat StatSocketRecvOverflow{
    "net.socket.recv_overflow",
    NetStatKind::Counter,
    NetStatScope::Lane,
    NetStatAlways,
    NetStatUnit::Count,
    "Datagrams dropped because the receive buffer was full (Linux, Android, memory sockets)"};
constinit NetStat StatSocketRecvTruncated{
    "net.socket.recv_truncated", NetStatKind::Counter,
    NetStatScope::Lane,          NetStatAlways,
    NetStatUnit::Count,          "Datagrams dropped for being longer than the buffer"};
constinit NetStat StatSocketBatchSize{"net.socket.batch_size", NetStatKind::Histogram,
                                      NetStatScope::Lane,      NetStatAlways,
                                      NetStatUnit::Count,      "Datagrams per socket call batch"};
constinit NetStat StatSocketSimDropped{
    "net.socket.sim_dropped", NetStatKind::Counter,
    NetStatScope::Lane,       NetStatAlways,
    NetStatUnit::Count,       "Datagrams dropped by the network condition simulator"};

Result<void> TryRegisterNetSocketStats() noexcept {
    NetStat* const stats[] = {
        &StatSocketRecvDatagrams, &StatSocketRecvBytes,     &StatSocketSentDatagrams,
        &StatSocketSentBytes,     &StatSocketRecvWireBytes, &StatSocketSentWireBytes,
        &StatSocketSendBlocked,   &StatSocketSendFailed,    &StatSocketRecvOverflow,
        &StatSocketRecvTruncated, &StatSocketBatchSize,     &StatSocketSimDropped};
    return NetStatRegistry::TryRegister(Span<NetStat* const>(stats));
}

} // namespace rocks::net
