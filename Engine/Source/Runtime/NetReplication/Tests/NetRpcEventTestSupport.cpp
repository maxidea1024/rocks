#include "NetRpcEventTestSupport.h"

#include "NetRpcMeterChecks.h"

namespace rocks::net::test {
namespace {

uint64 DropsAt(const NetStatBlock& stats, NetRpcStage stage, NetRpcDrop why) noexcept {
    const NetStat* stat = FindRpcDropStat(stage, why);
    return stat != nullptr ? stats.Total(*stat) : 0;
}

uint64 AllDropsAt(const NetStatBlock& stats, NetRpcStage stage) noexcept {
    uint64 total = 0;
    for (uint32 why = 0; why <= static_cast<uint32>(NetRpcDrop::WorldEnded); ++why) {
        total += DropsAt(stats, stage, static_cast<NetRpcDrop>(why));
    }

    return total;
}

} // namespace

RpcEventBed::RpcEventBed(ReplicationTypes& types, const RpcEventBedDesc& desc) noexcept
    : server(types, desc.server), count_(desc.clients), sink_(*this), expected_(types.allocator) {
    REQUIRE(count_ <= MaxClients);
    Rpcs().Configure(desc.settings, &server.stats);
    REQUIRE(server.registry.SetNetRpcSink(server.access, &sink_));
    Rpcs().SetHost(&sink_);
    for (uint32 at = 0; at < count_; ++at) {
        auto made = UniquePtr<ClientSide>::TryMake(types.allocator, types, desc.client);
        REQUIRE(made);
        clients_[at] = Move(made.Value());
        auto added = server.replication.AddConnection(0);
        REQUIRE(added);
        connections_[at] = added.Value();
    }
}

RpcEventBed::~RpcEventBed() {
    CHECK(IsBalanced());
    for (uint32 at = 0; at < count_; ++at) {
        clients_[at]->replication.EndRpcs(clients_[at]->context, NetRpcDrop::WorldEnded);
        CHECK(clients_[at]->replication.WaitingRpcCount() == 0);
        server.replication.RemoveConnection(connections_[at]);
        CHECK(Rpcs().PendingCalls(connections_[at]) == 0);
    }

    CHECK(server.registry.SetNetRpcSink(server.access, nullptr));
    Rpcs().SetHost(nullptr);
    CHECK((IsBalanced() && Rpcs().HeldCalls() == 0));
}

NetObjectId RpcEventBed::Register(ObjectHandle root, const RpcEventObjectDesc& desc) noexcept {
    auto made = server.replication.Register({.root = root,
                                             .filter = desc.filter,
                                             .keepWhenOutOfScope = desc.keep,
                                             .owner = desc.owner < 0 ? 0 : connections_[desc.owner],
                                             .custom = desc.custom},
                                            server.context);
    CHECK(made);
    return made ? made.Value() : NetObjectId{};
}

RpcEventBed::Object RpcEventBed::Add(const RpcEventObjectDesc& desc) noexcept {
    Object object{.root = server.Make<reflection_fixture::RpcEvents>()};
    object.id = Register(object.root.Handle(), desc);
    if (desc.sync) {
        (void)Sync();
    }

    return object;
}

bool RpcEventBed::Heard(const Object& object, int32 first, int32 count, uint32 at) noexcept {
    const auto* events = On(object, at);
    if (events == nullptr || events->failed || events->log.Size() != static_cast<usize>(count)) {
        return false;
    }

    for (int32 offset = 0; offset < count; ++offset) {
        if (events->log[static_cast<usize>(offset)] != first + offset) {
            return false;
        }
    }

    return true;
}

usize RpcEventBed::HeardCount(const Object& object, uint32 at) noexcept {
    const auto* events = On(object, at);
    return events != nullptr ? events->log.Size() : 0;
}

void RpcEventBed::Pass() noexcept {
    server.Pass();
    Rpcs().BeginPass(now);
}

void RpcEventBed::Write(TestPacket& packet, uint32 at, usize capacity) noexcept {
    WritePacket(server, connections_[at], packet, capacity);
}

ErrorCode RpcEventBed::Read(const TestPacket& packet, uint32 at) noexcept {
    return ReadPacket(*clients_[at], packet.Body());
}

void RpcEventBed::Resolve(const TestPacket& packet, bool delivered, uint32 at) noexcept {
    net::test::Resolve(server, connections_[at], packet, delivered);
}

uint32 RpcEventBed::Sync(usize capacity) noexcept {
    Pass();
    uint32 packets = 0;
    for (uint32 at = 0; at < count_; ++at) {
        packets += Deliver(server, *clients_[at], connections_[at], capacity);
    }

    return packets;
}

void RpcEventBed::Drain(uint32 at, usize capacity) noexcept {
    for (uint32 pass = 0; pass < 100 && Rpcs().PendingCalls(connections_[at]) != 0; ++pass) {
        Pass();
        (void)Deliver(server, *clients_[at], connections_[at], capacity);
    }

    CHECK(Rpcs().PendingCalls(connections_[at]) == 0);
}

void RpcEventBed::Started(uint32 at) noexcept {
    clients_[at]->replication.RunRpcs(clients_[at]->context);
}

void RpcEventBed::Expect(ObjectHandle object, ObjectHandle root) noexcept {
    CHECK(expected_.InsertOrAssign(object, root));
}

void RpcEventBed::Forget(ObjectHandle object) noexcept {
    CHECK(expected_.Erase(object));
}

uint64 RpcEventBed::CallDrops(NetRpcDrop why) const noexcept {
    return DropsAt(server.stats, NetRpcStage::Call, why);
}

uint64 RpcEventBed::SendDrops(NetRpcDrop why) const noexcept {
    return DropsAt(server.stats, NetRpcStage::Send, why);
}

uint64 RpcEventBed::ReceiveDrops(NetRpcDrop why, uint32 at) const noexcept {
    return DropsAt(clients_[at]->stats, NetRpcStage::Receive, why);
}

bool RpcEventBed::IsBalanced() const noexcept {
    usize pending = 0;
    bool balanced = true;
    for (uint32 at = 0; at < count_; ++at) {
        pending += server.replication.Rpcs().PendingCalls(connections_[at]);
        const uint64 ended = Got(StatRpcExecuted, at) + Got(StatRpcEmpty, at) +
                             AllDropsAt(clients_[at]->stats, NetRpcStage::Receive) +
                             clients_[at]->replication.WaitingRpcCount();
        balanced = balanced && Got(StatRpcReceived, at) == ended &&
                   ReceivesAgree(clients_[at]->replication.RpcMeter(), clients_[at]->stats);
    }

    const uint64 held = server.replication.Rpcs().HeldCalls();
    return balanced && SendsAgree(server.replication.RpcMeter(), server.stats) &&
           server.stats.Value(StatRpcHolding) == static_cast<double>(held) &&
           Sent(StatRpcCalled) ==
               Sent(StatRpcQueued) + AllDropsAt(server.stats, NetRpcStage::Call) + held &&
           Sent(StatRpcEnqueued) == Sent(StatRpcConfirmed) + Sent(StatRpcUnreliableSent) +
                                        AllDropsAt(server.stats, NetRpcStage::Send) + pending;
}

RpcRoute RpcEventBed::Sink::Route(ObjectHandle object, uint32 rpc) noexcept {
    bed_->server.stats.Add(StatRpcCalled);
    bed_->last = {.drop = bed_->Rpcs().Check(object, rpc)};
    if (bed_->last.drop != NetRpcDrop::None) {
        CountRpcDrop(&bed_->server.stats, NetRpcStage::Call, bed_->last.drop);
        return RpcRoute::Dropped;
    }

    return RpcRoute::Remote;
}

void RpcEventBed::Sink::Submit(ObjectHandle object, uint32 rpc,
                               Span<const void* const> arguments) noexcept {
    bed_->last = bed_->Rpcs().Submit(object, rpc, arguments, bed_->now);
    if (bed_->last.drop != NetRpcDrop::None) {
        CHECK(!bed_->last.held);
        CountRpcDrop(&bed_->server.stats, NetRpcStage::Call, bed_->last.drop);
    } else if (!bed_->last.held) {
        bed_->server.stats.Add(StatRpcQueued);
    }
}

ObjectHandle RpcEventBed::Sink::PendingRootOf(ObjectHandle object) noexcept {
    const ObjectHandle* root = bed_->expected_.Find(object);
    return root != nullptr ? *root : ObjectHandle{};
}

void RpcEventBed::Sink::OnHeldCall(ObjectHandle, const NetRpcSchema& rpc,
                                   const NetRpcSubmit& result) noexcept {
    CHECK((!result.held && !rpc.FullName().IsEmpty()));
    bed_->lastHeld = result;
    if (result.drop == NetRpcDrop::None) {
        bed_->server.stats.Add(StatRpcQueued);
    } else {
        CountRpcDrop(&bed_->server.stats, NetRpcStage::Call, result.drop);
    }
}

void RpcEventBed::Sink::Fail(ObjectHandle object, uint32 rpc, ErrorCode error) noexcept {
    CHECK(error == ErrorCode::OutOfMemory);
    bed_->Rpcs().FailCall(object, rpc);
    bed_->last = {.drop = NetRpcDrop::NoMemory};
    CountRpcDrop(&bed_->server.stats, NetRpcStage::Call, NetRpcDrop::NoMemory);
}

} // namespace rocks::net::test
