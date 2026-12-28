#include "NetServerCalls.h"

#include "NetWorldReplication.h"

#include <NetReplication/NetRpcStats.h>
#include <NetReplication/NetTypeSchema.h>
#include <NetTransport/NetEndpoint.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <World/World.h>

namespace rocks::net {

NetServerCalls::NetServerCalls(World& world, NetWorldReplication& replication,
                               NetEndpoint& endpoint, const NetTick& tick) noexcept
    : world_(world), replication_(replication), rpcs_(replication.Replication().Rpcs()),
      endpoint_(endpoint), tick_(tick) {
}

NetServerCalls::~NetServerCalls() {
    if (IsAttached() && !world_.Objects().SetNetRpcSink(world_.Access(), nullptr)) {
        platform::Fatal("The RPC calls of a server world could not be detached");
    }

    rpcs_.SetHost(nullptr); // 쥔 것을 세고 버린다
}

Result<void> NetServerCalls::TryAttach() noexcept {
    auto attached = world_.Objects().SetNetRpcSink(world_.Access(), this);
    if (attached) {
        rpcs_.SetHost(this);
    }

    return attached;
}

NetStatBlock& NetServerCalls::Stats() noexcept {
    return endpoint_.Stats().Host();
}

uint64 NetServerCalls::ServerTick() const noexcept {
    return tick_.value;
}

RpcRoute NetServerCalls::Route(ObjectHandle object, uint32 rpc) noexcept {
    Stats().Add(StatRpcCalled);
    const auto type = world_.Objects().AcquireType(world_.Access(), object);
    if (type && type.Value().NetRpcAt(rpc).net->target == RpcTarget::Server) {
        Stats().Add(StatRpcLocal);
        return RpcRoute::Local;
    }

    const NetRpcDrop drop =
        type ? WithLevelOr(rpcs_.Check(object, rpc), object) : NetRpcDrop::NoObject;
    if (drop != NetRpcDrop::None) {
        Drop(object, rpc, {.drop = drop});
        return RpcRoute::Dropped;
    }

    return RpcRoute::Remote;
}

void NetServerCalls::Submit(ObjectHandle object, uint32 rpc,
                            Span<const void* const> arguments) noexcept {
    const NetRpcSubmit sent = rpcs_.Submit(object, rpc, arguments, endpoint_.NowNs());
    if (sent.drop != NetRpcDrop::None) {
        Drop(object, rpc, sent);
    } else if (!sent.held) {
        Stats().Add(StatRpcQueued);
    }
}

void NetServerCalls::Fail(ObjectHandle object, uint32 rpc, ErrorCode error) noexcept {
    rpcs_.FailCall(object, rpc);
    Drop(object, rpc, {.drop = NetRpcDrop::NoMemory, .error = error});
}

void NetServerCalls::Drop(ObjectHandle object, uint32 rpc, const NetRpcSubmit& drop) noexcept {
    if (CountDrop(drop.drop)) {
        log_.Note(world_.Objects(), world_.Access(), object, rpc, drop, endpoint_.NowNs());
    }
}

NetRpcDrop NetServerCalls::WithLevelOr(NetRpcDrop drop, ObjectHandle object) const noexcept {
    return drop == NetRpcDrop::NotRegistered && replication_.IsInLeavingLevel(object)
               ? NetRpcDrop::WithLevel
               : drop;
}

bool NetServerCalls::CountDrop(NetRpcDrop drop) noexcept {
    CountRpcDrop(&Stats(), NetRpcStage::Call, drop);
    // 아무도 접속하지 않은 서버나 AI가 조종하는 Pawn에서는 정상이다. World가 끝나거나 레벨을 내리는
    // 것도 그렇다.
    return drop != NetRpcDrop::NoOwner && drop != NetRpcDrop::NoRecipient &&
           drop != NetRpcDrop::WorldEnded && drop != NetRpcDrop::WithLevel;
}

ObjectHandle NetServerCalls::PendingRootOf(ObjectHandle object) noexcept {
    return replication_.PendingRootOf(object);
}

bool NetServerCalls::WillHaveNumber(ObjectHandle object) noexcept {
    return replication_.WillHaveNumber(object);
}

void NetServerCalls::OnHeldCall(ObjectHandle object, const NetRpcSchema& rpc,
                                const NetRpcSubmit& result) noexcept {
    if (result.drop == NetRpcDrop::None) {
        Stats().Add(StatRpcQueued);
    } else if (CountDrop(WithLevelOr(result.drop, object))) {
        log_.Note(rpc.function->id, rpc.FullName(), result, endpoint_.NowNs());
    }
}

} // namespace rocks::net
