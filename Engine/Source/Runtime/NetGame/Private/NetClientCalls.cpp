#include "NetClientCalls.h"

#include "NetWorldReceiver.h"

#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetRpcStats.h>
#include <NetSession/NetSessionClient.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <World/World.h>

namespace rocks::net {

NetClientCalls::NetClientCalls(World& world, NetWorldReceiver& receiver, NetSessionClient& session,
                               const NetTick& tick, const NetClientRpcsDesc& desc) noexcept
    : world_(world), receiver_(receiver), session_(session), tick_(tick),
      rpcs_(receiver.Replication(), world.Objects(), world.Access(), desc) {
}

NetClientCalls::~NetClientCalls() {
    if (IsAttached() && !world_.Objects().SetNetRpcSink(world_.Access(), nullptr)) {
        platform::Fatal("The RPC calls of a client world could not be detached");
    }

    rpcs_.Close(NetRpcDrop::WorldEnded, &Stats());
}

Result<void> NetClientCalls::TryAttach() noexcept {
    return world_.Objects().SetNetRpcSink(world_.Access(), this);
}

NetStatBlock& NetClientCalls::Stats() noexcept {
    return session_.Endpoint().Stats().Host();
}

uint64 NetClientCalls::ServerTick() const noexcept {
    return tick_.value;
}

void NetClientCalls::BeginPass(const NetRpcSettings& settings) noexcept {
    rpcs_.SetSettings(settings);
    rpcs_.BeginPass(session_.Endpoint().NowNs(), &Stats());
}

bool NetClientCalls::WriteFrames(NetPacketWriter& packet) noexcept {
    return rpcs_.WriteFrames(packet, &Stats());
}

void NetClientCalls::SendMessages(NetMessageSender& sender) noexcept {
    rpcs_.SendMessages(sender, &Stats());
}

void NetClientCalls::OnMessageDelivered(uint32 sequence) noexcept {
    rpcs_.OnMessageDelivered(sequence, &Stats());
}

void NetClientCalls::OnPacketFate(const NetPacketFate& fate) noexcept {
    rpcs_.OnPacketFate(fate, &Stats());
}

void NetClientCalls::Close() noexcept {
    rpcs_.Close(NetRpcDrop::Disconnected, &Stats());
}

NetCloseReason NetClientCalls::Failure() const noexcept {
    return rpcs_.HasOverflowed() ? NetCloseReason::ReliableOverflow
           : lostReliable_       ? NetCloseReason::InternalError
                                 : NetCloseReason::None;
}

NetRpcDrop NetClientCalls::CheckLocal(ObjectHandle object) const noexcept {
    const NetClientReplication& replication = receiver_.Replication();
    const NetObjectReference target = replication.FindLive(object);
    return target.IsNull()                       ? NetRpcDrop::NoObject
           : !replication.IsOwned(target.object) ? NetRpcDrop::NotOwner
                                                 : NetRpcDrop::None;
}

RpcRoute NetClientCalls::Route(ObjectHandle object, uint32 rpc) noexcept {
    Stats().Add(StatRpcCalled);
    lastDrop_ = NetRpcDrop::None;
    const auto type = world_.Objects().AcquireType(world_.Access(), object);
    const bool forOwner = type && type.Value().NetRpcAt(rpc).net->target == RpcTarget::OwnerClient;
    const NetRpcDrop drop = forOwner ? CheckLocal(object) : rpcs_.Check(object, rpc);
    if (drop != NetRpcDrop::None) {
        Drop(object, rpc, {.drop = drop});
        return RpcRoute::Dropped;
    }

    if (forOwner) {
        Stats().Add(StatRpcLocal);
        return RpcRoute::Local;
    }

    return RpcRoute::Remote;
}

void NetClientCalls::Submit(ObjectHandle object, uint32 rpc,
                            Span<const void* const> arguments) noexcept {
    const NetRpcSubmit sent =
        rpcs_.Submit(object, rpc, arguments, session_.Endpoint().NowNs(), &Stats());
    if (sent.drop == NetRpcDrop::None) {
        Stats().Add(StatRpcQueued);
    } else {
        Drop(object, rpc, sent);
    }
}

void NetClientCalls::Fail(ObjectHandle object, uint32 rpc, ErrorCode error) noexcept {
    Drop(object, rpc, {.drop = NetRpcDrop::NoMemory, .error = error});
}

void NetClientCalls::Drop(ObjectHandle object, uint32 rpc, const NetRpcSubmit& drop) noexcept {
    lastDrop_ = drop.drop;
    CountRpcDrop(&Stats(), NetRpcStage::Call, drop.drop);
    log_.Note(world_.Objects(), world_.Access(), object, rpc, drop, session_.Endpoint().NowNs());
    if (drop.drop != NetRpcDrop::NoMemory) {
        return;
    }

    // 닿는다고 약속한 호출을 잃었다. 이어 가면 게임의 상태가 조용히 어긋난다.
    const auto type = world_.Objects().AcquireType(world_.Access(), object);
    lostReliable_ = lostReliable_ || !type || type.Value().NetRpcAt(rpc).net->reliable;
}

} // namespace rocks::net
