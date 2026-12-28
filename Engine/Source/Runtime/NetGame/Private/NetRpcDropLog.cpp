#include "NetRpcDropLog.h"

#include "NetGameLog.h"

#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetRpcLog.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>

namespace rocks::net {
namespace {

constexpr uint64 ReportIntervalNs = 10'000'000'000;

StringView WhyDropped(NetRpcDrop reason) noexcept {
    switch (reason) {
    case NetRpcDrop::NotOwner:
        return "this client does not own the object";
    case NetRpcDrop::NoObject:
        return "the server does not replicate the object to this client";
    case NetRpcDrop::NotRegistered:
        return "the object is not replicated now";
    case NetRpcDrop::TooEarly:
        return "it waited too long for the object to be registered, or too many calls did";
    case NetRpcDrop::UnreliableExpired:
        return "the object was not registered in time, and only reliable RPCs wait for that";
    case NetRpcDrop::NotStarted:
        return "the player has not started, and only reliable RPCs wait for that";
    case NetRpcDrop::Rate:
        return "it is called more often than its rate limit or the limit of the connection allows";
    case NetRpcDrop::BadArgument:
        return "an argument cannot be sent";
    case NetRpcDrop::TooLarge:
        return "its arguments are too large: an unreliable RPC has to fit in a packet, and a "
               "reliable one may have net.rpc.max_large_bytes and half of "
               "net.rpc.max_pending_bytes";
    case NetRpcDrop::NoMemory:
        return "there is no memory for its arguments";
    case NetRpcDrop::Disconnected:
        return "the connection is closing";
    case NetRpcDrop::WrongSide:
        return "it cannot be called on this side of the connection";
    default:
        return NetRpcDropName(reason);
    }
}

// NetRpcSchema::FullName과 같은 이름이다. 등록하지 않은 타입이라 표에 없을 수도 있다.
void WriteRpcName(const TypeLease& type, uint32 rpc, StringBuilderBase& out) noexcept {
    const FunctionSchema& function = type.NetRpcAt(rpc);
    out.AppendFormat("{}::{}", NetTypeName(type), NetToolName(function.toolName, function.name));
}

} // namespace

void LogRpcCall(NetRpcLog& log, const TypeLease& type, uint32 rpc, ObjectHandle object,
                const NetObjectReference& reference, NetRpcDrop drop) noexcept {
    if (!log.IsOn()) {
        return;
    }

    StringBuilder<128> name(NetAllocator());
    WriteRpcName(type, rpc, name);
    const NetRpcLogLine line{.rpc = name.View(), .object = reference, .handle = object};
    if (drop == NetRpcDrop::None) {
        log.Write("runs here:", line);
    } else {
        log.WriteDrop("call dropped", drop, line);
    }
}

void NetRpcDropLog::Note(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle object, uint32 rpc, const NetRpcSubmit& drop,
                         uint64 nowNs) noexcept {
    const auto type = registry.AcquireType(access, object);
    if (!type) {
        return; // 회수되는 객체다. 이름을 알 수 없다
    }

    const FunctionSchema& function = type.Value().NetRpcAt(rpc);
    StringBuilder<128> name(NetAllocator());
    WriteRpcName(type.Value(), rpc, name);
    Note(function.id, name.View(), drop, nowNs);
}

void NetRpcDropLog::Note(const Guid& function, StringView name, const NetRpcSubmit& drop,
                         uint64 nowNs) noexcept {
    const auto isRecent = [nowNs](const Entry& entry) noexcept {
        return entry.reason != NetRpcDrop::None && nowNs - entry.reportedNs < ReportIntervalNs;
    };
    Entry* place = nullptr;
    for (Entry& entry : entries_) {
        if (entry.reason == drop.drop && entry.function == function) {
            place = &entry;
            break;
        }

        // 알리지 못한 수가 없는 자리를 먼저 쓴다.
        if (!isRecent(entry) &&
            (place == nullptr || (place->unreported != 0 && entry.unreported == 0))) {
            place = &entry;
        }
    }

    if (place == nullptr) {
        ++forgotten_;
        return;
    }

    if (place->reason != drop.drop || !(place->function == function)) {
        forgotten_ += place->unreported;
        *place = Entry{.function = function, .reason = drop.drop};
    } else if (isRecent(*place)) {
        ++place->unreported;
        return;
    }

    StringBuilder<256> text(NetAllocator());
    text.AppendFormat("{} was dropped: {}", name, WhyDropped(drop.drop));
    if (!drop.parameter.IsEmpty()) {
        text.AppendFormat(" ({}: {})", drop.parameter, ErrorCodeName(drop.error));
    }

    if (place->unreported != 0) {
        text.AppendFormat("; {} more calls since the last report", place->unreported);
    }

    if (forgotten_ != 0) {
        text.AppendFormat("; {} calls of other RPCs were dropped without a report", forgotten_);
        forgotten_ = 0;
    }

    place->reportedNs = nowNs;
    place->unreported = 0;
    // 나가는 동안의 호출은 잘못이 아니다.
    if (drop.drop == NetRpcDrop::Disconnected) {
        Log::Info(LogNetGame, "{Text}", text.View());
    } else {
        Log::Warning(LogNetGame, "{Text}", text.View());
    }
}

} // namespace rocks::net
