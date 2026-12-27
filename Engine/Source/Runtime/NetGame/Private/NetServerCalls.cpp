#include "NetServerCalls.h"

#include <NetReplication/NetRpcStats.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <Platform/Fatal.h>
#include <World/World.h>

namespace rocks::net {

NetServerCalls::NetServerCalls(World& world, const NetTick& tick, NetStatBlock& stats) noexcept
    : world_(world), tick_(tick), stats_(stats) {
}

NetServerCalls::~NetServerCalls() {
    if (IsAttached() && !world_.Objects().SetNetRpcSink(world_.Access(), nullptr)) {
        platform::Fatal("The RPC calls of a server world could not be detached");
    }
}

Result<void> NetServerCalls::TryAttach() noexcept {
    return world_.Objects().SetNetRpcSink(world_.Access(), this);
}

uint64 NetServerCalls::ServerTick() const noexcept {
    return tick_.value;
}

RpcRoute NetServerCalls::Route(ObjectHandle object, uint32 rpc) noexcept {
    stats_.Add(StatRpcCalled);
    const auto type = world_.Objects().AcquireType(world_.Access(), object);
    if (type && type.Value().NetRpcAt(rpc).net->target == RpcTarget::Server) {
        stats_.Add(StatRpcLocal);
        return RpcRoute::Local;
    }

    // 클라이언트로 보내는 길은 NW7c에서 더한다.
    const NetRpcSubmit drop{.drop = type ? NetRpcDrop::WrongSide : NetRpcDrop::NoObject};
    CountRpcDrop(&stats_, NetRpcStage::Call, drop.drop);
    log_.Note(world_.Objects(), world_.Access(), object, rpc, drop,
              platform::MonotonicNanoseconds());
    return RpcRoute::Dropped;
}

void NetServerCalls::Submit(ObjectHandle, uint32, Span<const void* const>) noexcept {
    platform::Fatal("A server world sent an RPC that it had not routed to a client");
}

void NetServerCalls::Fail(ObjectHandle, uint32, ErrorCode) noexcept {
    platform::Fatal("A server world sent an RPC that it had not routed to a client");
}

} // namespace rocks::net
