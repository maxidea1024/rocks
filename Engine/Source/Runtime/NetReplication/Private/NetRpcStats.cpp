#include <NetReplication/NetRpcStats.h>

#include <Base/InitializerList.h>
#include <Core/Containers/InlineArray.h>
#include <NetBase/NetStatRegistry.h>
#include <Platform/Fatal.h>

namespace rocks::net {
namespace {

// 까닭 하나의 누적 수다.
struct DropStat {
    NetRpcDrop reason;
    NetStat stat;
};

consteval DropStat Drop(NetRpcDrop reason, const char* name, const char* help) noexcept {
    return DropStat{reason, NetStat{name, NetStatKind::Counter, NetStatScope::Host, NetStatAlways,
                                    NetStatUnit::Count, help}};
}

constinit DropStat CallDrops[] = {
    Drop(NetRpcDrop::NotOwner, "net.rpc.dropped_calls.not_owner",
         "RPC calls dropped because the caller does not own the object"),
    Drop(NetRpcDrop::NoObject, "net.rpc.dropped_calls.no_object",
         "RPC calls dropped because the other side does not have the object"),
    Drop(NetRpcDrop::NotStarted, "net.rpc.dropped_calls.not_started",
         "Unreliable RPC calls dropped because the player has not started"),
    Drop(NetRpcDrop::Rate, "net.rpc.dropped_calls.rate", "RPC calls dropped over the rate limit"),
    Drop(NetRpcDrop::BadArgument, "net.rpc.dropped_calls.bad_argument",
         "RPC calls dropped because an argument cannot be sent"),
    Drop(NetRpcDrop::TooLarge, "net.rpc.dropped_calls.too_large",
         "RPC calls dropped because their arguments are too large"),
    Drop(NetRpcDrop::NoMemory, "net.rpc.dropped_calls.no_memory",
         "RPC calls dropped because memory ran out"),
    Drop(NetRpcDrop::Disconnected, "net.rpc.dropped_calls.disconnected",
         "RPC calls dropped because the connection is closed or closing"),
    Drop(NetRpcDrop::WrongSide, "net.rpc.dropped_calls.wrong_side",
         "RPC calls dropped because this side cannot call them"),
    Drop(NetRpcDrop::NoOwner, "net.rpc.dropped_calls.no_owner",
         "Calls to the owning client of an object that no client owns"),
    Drop(NetRpcDrop::NoRecipient, "net.rpc.dropped_calls.no_recipient",
         "RPC calls that no connected client should receive"),
    Drop(NetRpcDrop::NotRegistered, "net.rpc.dropped_calls.not_registered",
         "RPC calls dropped because the object is not replicated"),
    Drop(NetRpcDrop::WithLevel, "net.rpc.dropped_calls.with_level",
         "RPC calls dropped because the level of the object is being unloaded"),
    Drop(NetRpcDrop::TooEarly, "net.rpc.dropped_calls.too_early",
         "RPC calls that waited too long, or with too many others, for the object to be "
         "registered"),
    Drop(NetRpcDrop::UnreliableExpired, "net.rpc.dropped_calls.unreliable_expired",
         "Unreliable RPC calls that waited too long for the object to be registered"),
    Drop(NetRpcDrop::WorldEnded, "net.rpc.dropped_calls.world_ended",
         "RPC calls that waited for the object to be registered when the world ended"),
    Drop(NetRpcDrop::InNetStep, "net.rpc.dropped_calls.in_net_step",
         "RPC calls that a client made inside NetStep"),
};

constinit DropStat SendDrops[] = {
    Drop(NetRpcDrop::UnreliableExpired, "net.rpc.dropped.unreliable_expired",
         "Unreliable RPCs that waited too long to be sent"),
    Drop(NetRpcDrop::PartGone, "net.rpc.dropped.part_gone",
         "RPCs not sent because their component was removed"),
    Drop(NetRpcDrop::NotOwner, "net.rpc.dropped.not_owner",
         "RPCs not sent because the object is no longer owned"),
    Drop(NetRpcDrop::ObjectGone, "net.rpc.dropped.object_gone",
         "RPCs not sent because their object is gone"),
    Drop(NetRpcDrop::StaleEpoch, "net.rpc.dropped.stale_epoch",
         "RPCs not sent because the object was created again"),
    Drop(NetRpcDrop::OutOfScope, "net.rpc.dropped.out_of_scope",
         "RPCs not sent because the object left the scope of the connection"),
    Drop(NetRpcDrop::WithObject, "net.rpc.dropped.with_object",
         "RPCs not sent because the object was destroyed"),
    Drop(NetRpcDrop::ObjectTooLarge, "net.rpc.dropped.object_too_large",
         "RPCs not sent because the object is too large to be sent"),
    Drop(NetRpcDrop::TooLarge, "net.rpc.dropped.too_large",
         "RPCs not sent because they are larger than a message may be"),
    Drop(NetRpcDrop::NoMemory, "net.rpc.dropped.no_memory", "RPCs not sent because memory ran out"),
    Drop(NetRpcDrop::Disconnected, "net.rpc.dropped.disconnected",
         "RPCs not confirmed when the connection closed"),
    Drop(NetRpcDrop::WorldEnded, "net.rpc.dropped.world_ended",
         "RPCs not confirmed when the world ended"),
};

constinit DropStat ReceiveDrops[] = {
    Drop(NetRpcDrop::Rate, "net.rpc.received_dropped.rate",
         "Received unreliable RPCs dropped over a limit"),
    Drop(NetRpcDrop::NotOwner, "net.rpc.received_dropped.not_owner",
         "Received RPCs dropped because the sender does not own the object"),
    Drop(NetRpcDrop::NoObject, "net.rpc.received_dropped.no_object",
         "Received RPCs dropped because their object is gone"),
    Drop(NetRpcDrop::StaleEpoch, "net.rpc.received_dropped.stale_epoch",
         "Received RPCs dropped because they are for an earlier object"),
    Drop(NetRpcDrop::ArgUnresolved, "net.rpc.received_dropped.arg_unresolved",
         "Received RPCs dropped because an argument refers to something that is not here"),
    Drop(NetRpcDrop::CallerGone, "net.rpc.received_dropped.caller_gone",
         "Received RPCs dropped because their sender left"),
    Drop(NetRpcDrop::NotStarted, "net.rpc.received_dropped.not_started",
         "Received RPCs dropped because their sender or object has not started"),
    Drop(NetRpcDrop::ValidationFailed, "net.rpc.received_dropped.validation_failed",
         "Received RPCs that their validation function refused"),
    Drop(NetRpcDrop::Violation, "net.rpc.received_dropped.violation",
         "Received RPCs dropped because they break the protocol"),
    Drop(NetRpcDrop::NoMemory, "net.rpc.received_dropped.no_memory",
         "Received unreliable RPCs dropped because memory ran out"),
    Drop(NetRpcDrop::Disconnected, "net.rpc.received_dropped.disconnected",
         "Received RPCs that had not run when the connection closed"),
    Drop(NetRpcDrop::WorldEnded, "net.rpc.received_dropped.world_ended",
         "Received RPCs that had not run when the world ended"),
};

Span<DropStat> DropsOf(NetRpcStage stage) noexcept {
    switch (stage) {
    case NetRpcStage::Call:
        return Span<DropStat>(CallDrops);
    case NetRpcStage::Send:
        return Span<DropStat>(SendDrops);
    case NetRpcStage::Receive:
        break;
    }

    return Span<DropStat>(ReceiveDrops);
}

} // namespace

constinit NetStat StatRpcCalled{"net.rpc.called", NetStatKind::Counter, NetStatScope::Host,
                                NetStatAlways,    NetStatUnit::Count,   "RPC calls made here"};
constinit NetStat StatRpcLocal{"net.rpc.local",    NetStatKind::Counter,
                               NetStatScope::Host, NetStatAlways,
                               NetStatUnit::Count, "RPC calls that ran here at once"};
constinit NetStat StatRpcQueued{"net.rpc.queued", NetStatKind::Counter, NetStatScope::Host,
                                NetStatAlways,    NetStatUnit::Count,   "RPC calls to be sent"};

constinit NetStat StatRpcEnqueued{
    "net.rpc.enqueued", NetStatKind::Counter,
    NetStatScope::Host, NetStatAlways,
    NetStatUnit::Count, "RPCs waiting for a connection, each connection counted"};
constinit NetStat StatRpcConfirmed{"net.rpc.confirmed", NetStatKind::Counter,
                                   NetStatScope::Host,  NetStatAlways,
                                   NetStatUnit::Count,  "Reliable RPCs that the other side has"};
constinit NetStat StatRpcUnreliableSent{"net.rpc.unreliable_sent", NetStatKind::Counter,
                                        NetStatScope::Host,        NetStatAlways,
                                        NetStatUnit::Count,        "Unreliable RPCs sent"};
constinit NetStat StatRpcResent{"net.rpc.resent",   NetStatKind::Counter,
                                NetStatScope::Host, NetStatAlways,
                                NetStatUnit::Count, "Reliable RPCs sent again after a loss"};
constinit NetStat StatRpcLarge{"net.rpc.large",    NetStatKind::Counter,
                               NetStatScope::Host, NetStatAlways,
                               NetStatUnit::Count, "Reliable RPCs sent as a message of their own"};
constinit NetStat StatRpcUnresolvedArg{
    "net.rpc.unresolved_arg",
    NetStatKind::Counter,
    NetStatScope::Host,
    NetStatAlways,
    NetStatUnit::Count,
    "RPC arguments that are null for the other side, because it does not have the object"};

constinit NetStat StatRpcReceived{"net.rpc.received", NetStatKind::Counter,
                                  NetStatScope::Host, NetStatAlways,
                                  NetStatUnit::Count, "RPCs received for the first time"};
constinit NetStat StatRpcExecuted{"net.rpc.executed", NetStatKind::Counter,
                                  NetStatScope::Host, NetStatAlways,
                                  NetStatUnit::Count, "Received RPCs that ran"};
constinit NetStat StatRpcEmpty{
    "net.rpc.empty",    NetStatKind::Counter,
    NetStatScope::Host, NetStatAlways,
    NetStatUnit::Count, "Received reliable RPCs that their sender had cancelled"};
constinit NetStat StatRpcDuplicate{"net.rpc.duplicate", NetStatKind::Counter,
                                   NetStatScope::Host,  NetStatAlways,
                                   NetStatUnit::Count,  "Reliable RPCs received again"};
constinit NetStat StatRpcRetried{
    "net.rpc.retried",  NetStatKind::Counter,
    NetStatScope::Host, NetStatAlways,
    NetStatUnit::Count, "RPCs that could not be taken yet and must be sent again"};
constinit NetStat StatRpcDeferredRate{
    "net.rpc.deferred_rate", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,           NetStatUnit::Count,   "Reliable RPCs that waited for a rate limit"};
constinit NetStat StatRpcEpochSkipped{
    "net.rpc.epoch_skipped", NetStatKind::Counter, NetStatScope::Host,
    NetStatAlways,           NetStatUnit::Count,   "RPC frames skipped, for another world"};
constinit NetStat StatRpcQueueDepth{"net.rpc.queue_depth", NetStatKind::Gauge,
                                    NetStatScope::Host,    NetStatAlways,
                                    NetStatUnit::Count,    "Received RPCs that are ready to run"};
constinit NetStat StatRpcWaiting{
    "net.rpc.waiting", NetStatKind::Gauge, NetStatScope::Host,
    NetStatAlways,     NetStatUnit::Count, "Received reliable RPCs that wait for an earlier one"};

constinit NetStat StatRpcHolding{
    "net.rpc.holding", NetStatKind::Gauge, NetStatScope::Host,
    NetStatAlways,     NetStatUnit::Count, "RPC calls that wait for an object to be registered"};

const NetStat* FindRpcDropStat(NetRpcStage stage, NetRpcDrop reason) noexcept {
    for (const DropStat& entry : DropsOf(stage)) {
        if (entry.reason == reason) {
            return &entry.stat;
        }
    }

    return nullptr;
}

void CountRpcDrop(NetStatBlock* stats, NetRpcStage stage, NetRpcDrop reason,
                  uint64 count) noexcept {
    const NetStat* stat = FindRpcDropStat(stage, reason);
    if (stat == nullptr) {
        platform::Fatal("an RPC was dropped for a reason that has no statistic at this stage");
    }

    if (stats != nullptr && count != 0) {
        stats->Add(*stat, count);
    }
}

StringView NetRpcDropName(NetRpcDrop reason) noexcept {
    switch (reason) {
    case NetRpcDrop::None:
        break;
    case NetRpcDrop::NotOwner:
        return "not_owner";
    case NetRpcDrop::NoObject:
        return "no_object";
    case NetRpcDrop::NotStarted:
        return "not_started";
    case NetRpcDrop::Rate:
        return "rate";
    case NetRpcDrop::BadArgument:
        return "bad_argument";
    case NetRpcDrop::TooLarge:
        return "too_large";
    case NetRpcDrop::NoMemory:
        return "no_memory";
    case NetRpcDrop::Disconnected:
        return "disconnected";
    case NetRpcDrop::WrongSide:
        return "wrong_side";
    case NetRpcDrop::UnreliableExpired:
        return "unreliable_expired";
    case NetRpcDrop::PartGone:
        return "part_gone";
    case NetRpcDrop::ObjectGone:
        return "object_gone";
    case NetRpcDrop::StaleEpoch:
        return "stale_epoch";
    case NetRpcDrop::ArgUnresolved:
        return "arg_unresolved";
    case NetRpcDrop::CallerGone:
        return "caller_gone";
    case NetRpcDrop::ValidationFailed:
        return "validation_failed";
    case NetRpcDrop::Violation:
        return "violation";
    case NetRpcDrop::NoOwner:
        return "no_owner";
    case NetRpcDrop::NoRecipient:
        return "no_recipient";
    case NetRpcDrop::NotRegistered:
        return "not_registered";
    case NetRpcDrop::WithLevel:
        return "with_level";
    case NetRpcDrop::TooEarly:
        return "too_early";
    case NetRpcDrop::OutOfScope:
        return "out_of_scope";
    case NetRpcDrop::WithObject:
        return "with_object";
    case NetRpcDrop::ObjectTooLarge:
        return "object_too_large";
    case NetRpcDrop::WorldEnded:
        return "world_ended";
    case NetRpcDrop::InNetStep:
        return "in_net_step";
    }

    return "none";
}

Result<void> TryRegisterNetRpcStats() noexcept {
    InlineArray<NetStat*, 64> stats;
    for (NetStat* stat :
         {&StatRpcCalled, &StatRpcLocal, &StatRpcQueued, &StatRpcEnqueued, &StatRpcConfirmed,
          &StatRpcUnreliableSent, &StatRpcResent, &StatRpcLarge, &StatRpcUnresolvedArg,
          &StatRpcReceived, &StatRpcExecuted, &StatRpcEmpty, &StatRpcDuplicate, &StatRpcRetried,
          &StatRpcDeferredRate, &StatRpcEpochSkipped, &StatRpcQueueDepth, &StatRpcWaiting,
          &StatRpcHolding}) {
        stats.PushBack(stat);
    }

    for (const NetRpcStage stage : {NetRpcStage::Call, NetRpcStage::Send, NetRpcStage::Receive}) {
        for (DropStat& entry : DropsOf(stage)) {
            stats.PushBack(&entry.stat);
        }
    }

    return NetStatRegistry::TryRegister(Span<NetStat* const>(stats.Data(), stats.Size()));
}

} // namespace rocks::net
