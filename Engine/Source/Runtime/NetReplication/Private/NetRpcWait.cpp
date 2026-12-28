#include "NetRpcWait.h"

#include "NetReplicationLog.h"

#include <NetReplication/NetStateText.h>

namespace rocks::net {

StringView NetRpcWaitText(NetRpcWait wait) noexcept {
    switch (wait) {
    case NetRpcWait::Send:
        return "waits for room in a packet";
    case NetRpcWait::Confirm:
        return "sent, not confirmed";
    case NetRpcWait::Argument:
        return "waits until the other side has the objects in its arguments";
    case NetRpcWait::Create:
        return "waits until the other side has the object";
    case NetRpcWait::Paused:
        return "waits until the object is in scope again";
    case NetRpcWait::Blocked:
        return "the object is too large to send";
    case NetRpcWait::Settle:
        return "waits until packets sent before it are confirmed or lost";
    case NetRpcWait::End:
        return "goes with the end of the object, which is not confirmed";
    case NetRpcWait::LargeTurn:
        return "waits for its turn among the large messages";
    case NetRpcWait::PlayerStart:
        return "waits until the server starts this player";
    case NetRpcWait::Behind:
        return "behind the one before";
    case NetRpcWait::Earlier:
        return "arrived before an earlier one";
    case NetRpcWait::Start:
        return "waits until the object has started";
    case NetRpcWait::Rate:
        return "over its rate limit";
    case NetRpcWait::Memory:
        return "waits for memory";
    }

    return "";
}

void WarnNetRpcStall(const NetRpcStall& stall, uint32 connection, bool received,
                     uint64 quiet) noexcept {
    StringBuilder<> text(NetAllocator());
    text.AppendFormat("{} reliable RPCs of object ", stall.count);
    AppendObjectId(text, stall.object);
    if (connection != 0) {
        text.AppendFormat(received ? " from connection {}" : " to connection {}", connection);
    } else {
        text.Append(received ? " from the server" : " to the server");
    }

    text.AppendFormat(" have not moved for {:.1f} s. The first is {}: {}",
                      static_cast<double>(stall.waitedNs) / 1e9,
                      stall.rpc.IsEmpty() ? StringView("one that was given up") : stall.rpc,
                      NetRpcWaitText(stall.wait));
    if (quiet != 0) {
        text.AppendFormat(". {} other objects were stuck since the last warning", quiet);
    }

    Log::Warning(LogNetRepl, "{Text}", text.View());
}

void WarnNetRpcStalls(uint32 connection, bool received, uint64 quiet) noexcept {
    Log::Warning(LogNetRepl,
                 "Reliable RPCs of {Count} more objects {Direction} connection {Connection} (0 is "
                 "the server) did not move for 5 s",
                 quiet, received ? "from" : "to", connection);
}

bool NetRpcWaitList::Begin() noexcept {
    if (count_++ >= MaxShown) {
        return false;
    }

    out_.Append(count_ == 1 ? "" : ", ");
    return true;
}

void NetRpcWaitList::Add(uint16 sequence, StringView name, NetRpcWait wait) noexcept {
    if (Begin()) {
        out_.AppendFormat("{} {} ({})", uint32{sequence},
                          name.IsEmpty() ? StringView("given up") : name, NetRpcWaitText(wait));
    }
}

void NetRpcWaitList::AddUnreliable(StringView name) noexcept {
    if (Begin()) {
        out_.AppendFormat("{} (unreliable)", name);
    }
}

void NetRpcWaitList::Finish() noexcept {
    if (count_ == 0) {
        out_.Append("nothing");
    } else if (count_ > MaxShown) {
        out_.AppendFormat(", {} more", count_ - MaxShown);
    }
}

void NetRpcWaitingStreams::Add(uint32 connection, NetObjectId object, usize count,
                               NetRpcWait first) noexcept {
    if (count == 0 || streams_++ >= MaxShown) {
        return;
    }

    AppendObjectId(out_.Append("  waiting on object "), object);
    if (connection != 0) {
        out_.AppendFormat(", connection {}", connection);
    }

    out_.AppendFormat(": {}, the first {}\n", count, NetRpcWaitText(first));
}

void NetRpcWaitingStreams::Finish() noexcept {
    if (streams_ > MaxShown) {
        out_.AppendFormat("  waiting on {} more objects\n", streams_ - MaxShown);
    }
}

} // namespace rocks::net
