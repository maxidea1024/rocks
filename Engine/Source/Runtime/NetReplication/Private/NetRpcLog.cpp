#include "NetReplicationLog.h"
#include "NetRpcArguments.h"

#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetRpcLog.h>
#include <NetReplication/NetStateText.h>

namespace rocks::net {
namespace {

constexpr uint64 WindowNs = 1'000'000'000;

} // namespace

NetRpcLog::~NetRpcLog() {
    Flush();
}

void NetRpcLog::Flush() noexcept {
    if (skipped_ != 0) {
        Log::Info(LogNetRepl,
                  "{Count} more RPC lines were not written: net.debug.log_rpc writes {Max} "
                  "in a second",
                  skipped_, MaxLines);
        skipped_ = 0;
    }
}

void NetRpcLog::BeginPass(bool enabled, uint64 nowNs) noexcept {
    enabled_ = enabled;
    if (!IsOn() || nowNs - windowNs_ >= WindowNs) {
        Flush();
        windowNs_ = nowNs;
        written_ = 0;
    }
}

void NetRpcLog::Write(StringView what, const NetRpcLogLine& line) noexcept {
    if (!IsOn()) {
        return;
    }

    if (written_ >= MaxLines) {
        ++skipped_;
        return;
    }

    ++written_;
    StringBuilder<> text(NetAllocator());
    text.AppendFormat("RPC {} {}", what, line.rpc.IsEmpty() ? StringView("(unknown)") : line.rpc);
    if (!line.object.object.IsNull()) {
        AppendObjectId(text.Append(", object "), line.object.object);
        if (line.object.part != 0) {
            text.AppendFormat("/{}", line.object.part);
        }
    } else if (!line.handle.IsNull()) {
        text.AppendFormat(", unregistered object {}.{}", line.handle.slot, line.handle.generation);
    }

    if (line.connection != 0) {
        text.AppendFormat(", connection {}", line.connection);
    }

    if (!line.receivers.IsEmpty()) {
        text.AppendFormat(", connections {}", line.receivers);
    }

    if (line.hasSequence) {
        text.AppendFormat(", number {}", uint32{line.sequence});
    }

    if (line.arguments != nullptr && line.references != nullptr) {
        text.Append(", ");
        line.arguments->Describe(*line.references, MaxArgumentBytes, text);
    }

    Log::Info(LogNetRepl, "{Text}", text.View());
}

void NetRpcLog::WriteDrop(StringView stage, NetRpcDrop why, const NetRpcLogLine& line) noexcept {
    if (IsOn()) {
        StringBuilder<64> what(NetAllocator());
        what.AppendFormat("{} ({}):", stage, NetRpcDropName(why));
        Write(what.View(), line);
    }
}

} // namespace rocks::net
