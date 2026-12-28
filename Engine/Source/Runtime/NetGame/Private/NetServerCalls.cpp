#include "NetServerCalls.h"

#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetRpcStats.h>
#include <NetTransport/NetEndpoint.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <World/World.h>

namespace rocks::net {

NetServerCalls::NetServerCalls(World& world, NetRpcOutbox& rpcs, NetEndpoint& endpoint,
                               const NetTick& tick) noexcept
    : world_(world), rpcs_(rpcs), endpoint_(endpoint), tick_(tick) {
}

NetServerCalls::~NetServerCalls() {
    if (IsAttached() && !world_.Objects().SetNetRpcSink(world_.Access(), nullptr)) {
        platform::Fatal("The RPC calls of a server world could not be detached");
    }
}

Result<void> NetServerCalls::TryAttach() noexcept {
    return world_.Objects().SetNetRpcSink(world_.Access(), this);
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

    const NetRpcDrop drop = type ? rpcs_.Check(object, rpc) : NetRpcDrop::NoObject;
    if (drop != NetRpcDrop::None) {
        Drop(object, rpc, {.drop = drop});
        return RpcRoute::Dropped;
    }

    return RpcRoute::Remote;
}

void NetServerCalls::Submit(ObjectHandle object, uint32 rpc,
                            Span<const void* const> arguments) noexcept {
    const NetRpcSubmit sent = rpcs_.Submit(object, rpc, arguments, endpoint_.NowNs());
    if (sent.drop == NetRpcDrop::None) {
        Stats().Add(StatRpcQueued);
    } else {
        Drop(object, rpc, sent);
    }
}

void NetServerCalls::Fail(ObjectHandle object, uint32 rpc, ErrorCode error) noexcept {
    rpcs_.FailCall(object, rpc);
    Drop(object, rpc, {.drop = NetRpcDrop::NoMemory, .error = error});
}

void NetServerCalls::Drop(ObjectHandle object, uint32 rpc, const NetRpcSubmit& drop) noexcept {
    CountRpcDrop(&Stats(), NetRpcStage::Call, drop.drop);
    // 아무도 접속하지 않은 서버나 AI가 조종하는 Pawn에서는 정상이다.
    if (drop.drop != NetRpcDrop::NoOwner && drop.drop != NetRpcDrop::NoRecipient) {
        log_.Note(world_.Objects(), world_.Access(), object, rpc, drop, endpoint_.NowNs());
    }
}

} // namespace rocks::net
