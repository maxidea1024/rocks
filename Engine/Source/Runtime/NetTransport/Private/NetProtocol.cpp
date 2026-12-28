#include <NetTransport/NetPath.h>
#include <NetTransport/NetProtocol.h>

namespace rocks::net {

const char* NetPathKindName(NetPathKind kind) noexcept {
    static constexpr const char* Names[NetPathKindCount] = {"direct", "punched", "relayed",
                                                            "platform", "in_process"};
    const uint8 index = static_cast<uint8>(kind);
    return index < NetPathKindCount ? Names[index] : "unknown";
}

const char* NetFrameKindName(NetFrameKind kind) noexcept {
    static constexpr const char* Names[NetFrameKindCount] = {
        "padding", "ack",   "open",  "close",    "ping",   "pong",  "message",
        "state",   "input", "clock", "datagram", "tokens", "debug", "rpc",
    };
    const uint8 index = static_cast<uint8>(kind);
    return index < NetFrameKindCount ? Names[index] : "unknown";
}

const char* NetCloseReasonName(NetCloseReason reason) noexcept {
    static constexpr const char* Names[NetCloseReasonCount] = {
        "none",
        "quit",
        "timeout",
        "protocol_mismatch",
        "schema_mismatch",
        "content_mismatch",
        "auth_failed",
        "auth_timeout",
        "server_full",
        "rejected",
        "kicked",
        "banned",
        "protocol_violation",
        "flood",
        "reliable_overflow",
        "rpc_validation_failed",
        "rpc_flood",
        "server_shutdown",
        "travel",
        "path_lost",
        "superseded",
        "internal_error",
        "join_timeout",
        "start_timeout",
    };
    const uint8 index = static_cast<uint8>(reason);
    return index < NetCloseReasonCount ? Names[index] : "unknown";
}

} // namespace rocks::net
