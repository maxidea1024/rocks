#include "NetRpcTestSupport.h"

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

uint32 Connect(ServerSide& server) noexcept {
    auto added = server.replication.AddConnection(0);
    CHECK(added);
    return added ? added.Value() : 0;
}

} // namespace

RpcBed::RpcBed(ReplicationTypes& types, const RpcBedDesc& desc) noexcept
    : server(types, desc.server), client(types, {.worldEpoch = desc.server.worldEpoch}),
      connection(Connect(server)), sender(client.replication, client.registry, client.host.access,
                                          {.settings = desc.settings,
                                           .worldEpoch = desc.server.worldEpoch,
                                           .firstPacket = FirstPacket,
                                           .placed = desc.clientPlaces}),
      receiver(server.replication, server.registry, server.access, *this,
               {.settings = desc.settings, .placed = desc.serverPlaces, .stats = &server.stats}),
      sink(*this), player(server.Make<reflection_fixture::ReplicatedModel>()) {
    REQUIRE(receiver.AddConnection(connection, now));
    REQUIRE(client.replication.TryPrepareRpcMeter());
    REQUIRE(client.registry.SetNetRpcSink(client.host.access, &sink));
    if (desc.started) {
        Start();
    }
}

RpcBed::~RpcBed() {
    CHECK(IsBalanced());
    sender.Close(NetRpcDrop::Disconnected, &client.stats);
    receiver.Clear();
    CHECK((sender.PendingCalls() == 0 && sender.PendingBytes() == 0));
    CHECK((receiver.QueuedCount() == 0 && receiver.HeldCount() == 0));
    CHECK(IsBalanced());
    CHECK(client.registry.SetNetRpcSink(client.host.access, nullptr));
}

void RpcBed::Start() noexcept {
    receiver.SetStarted(connection);
    sender.SetStarted();
}

NetObjectId RpcBed::Register(ObjectHandle root, const RpcObjectDesc& desc) noexcept {
    auto made = server.replication.Register({.root = root,
                                             .filter = desc.filter,
                                             .keepWhenOutOfScope = desc.keep,
                                             .owner = desc.owned ? connection : 0},
                                            server.context);
    CHECK(made);
    return made ? made.Value() : NetObjectId{};
}

void RpcBed::Own(NetObjectId id, bool owned) noexcept {
    CHECK(server.replication.SetOwner(id, owned ? connection : 0));
}

void RpcBed::Sync() noexcept {
    server.Pass();
    (void)Deliver(server, client, connection);
}

void RpcBed::Write(RpcPacket& packet, usize capacity, usize ledgerItems) noexcept {
    NetPacketWriter writer(Span<uint8>(packet.body, capacity), ledgerItems);
    writer.BeginFrame(NetFrameKind::Ping).WriteBits(0, 64);
    CHECK(writer.EndFrame());
    packet.more = sender.WriteFrames(writer, &client.stats);
    packet.bytes = writer.FrameCount() == 1 ? 0 : writer.Body().Size();
    packet.number = packets_++;
    packet.refused = false;
    packet.itemCount = 0;
    for (const NetPacketItem& item : writer.Items()) {
        packet.items[packet.itemCount++] = item;
    }
}

NetFrameOutcome RpcBed::ReadBytes(Span<const uint8> content) noexcept {
    NetBitReader reader(content);
    return receiver.ReadFrame(connection, reader, now, tick);
}

NetFrameOutcome RpcBed::Read(RpcPacket& packet) noexcept {
    NetFrameReader frames(packet.Body());
    NetFrameView frame;
    NetFrameOutcome outcome = NetFrameOutcome::Accepted;
    while (outcome == NetFrameOutcome::Accepted && frames.Next(frame)) {
        if (frame.kind == NetFrameKind::Rpc) {
            outcome = ReadBytes(frame.content);
        }
    }

    CHECK(!frames.HasFailed());
    packet.refused = outcome != NetFrameOutcome::Accepted;
    return outcome;
}

void RpcBed::Resolve(const RpcPacket& packet, bool delivered) noexcept {
    NetPacketFate fate;
    fate.number = packet.number;
    fate.delivered = delivered;
    fate.eliciting = true;
    fate.items = Span<const NetPacketItem>(packet.items, packet.itemCount);
    sender.OnPacketFate(fate, &client.stats);
}

uint32 RpcBed::Carry(usize capacity) noexcept {
    sender.BeginPass(now, &client.stats);
    uint32 count = 0;
    RpcPacket packet;
    do {
        Write(packet, capacity);
        if (packet.bytes == 0) {
            break;
        }

        CHECK(Read(packet) != NetFrameOutcome::Rejected);
        Resolve(packet, !packet.refused);
        ++count;
        // 받지 못한 것은 다음에 다시 간다.
    } while (packet.more && !packet.refused && count < 10'000);

    return count;
}

void RpcBed::Run() noexcept {
    receiver.Run(now);
}

void RpcBed::Exchange(usize capacity) noexcept {
    (void)Carry(capacity);
    Run();
}

uint64 RpcBed::SendDrops(NetRpcDrop why) const noexcept {
    return DropsAt(client.stats, NetRpcStage::Send, why);
}

uint64 RpcBed::ReceiveDrops(NetRpcDrop why) const noexcept {
    return DropsAt(server.stats, NetRpcStage::Receive, why);
}

bool RpcBed::IsBalanced() const noexcept {
    return Sent(StatRpcEnqueued) == Sent(StatRpcConfirmed) + Sent(StatRpcUnreliableSent) +
                                        AllDropsAt(client.stats, NetRpcStage::Send) +
                                        sender.PendingCalls() &&
           Got(StatRpcReceived) == Got(StatRpcExecuted) + Got(StatRpcEmpty) +
                                       AllDropsAt(server.stats, NetRpcStage::Receive) +
                                       receiver.QueuedCount() + receiver.HeldCount() &&
           SendsAgree(client.replication.RpcMeter(), client.stats) &&
           ReceivesAgree(server.replication.RpcMeter(), server.stats);
}

bool RpcBed::FindSender(uint32 connection_, NetRpcSender& found) noexcept {
    CHECK(connection_ == connection);
    found.player = player.Handle();
    found.connection = PublicConnection;
    return !gone;
}

bool RpcBed::CanRun(ObjectHandle object) noexcept {
    return dying.IsNull() || object != dying;
}

void RpcBed::OnViolation(uint32 connection_, StringView rpc, StringView what) noexcept {
    CHECK((connection_ == connection && !what.IsEmpty()));
    gone = gone || ++violations > allowedViolations;
    lastRpc = rpc;
    lastWhat = what;
}

void RpcBed::OnFlood(uint32 connection_, StringView rpc) noexcept {
    CHECK(connection_ == connection);
    ++floods;
    lastRpc = rpc;
    gone = true;
}

void RpcBed::OnValidationFailed(uint32 connection_, StringView rpc) noexcept {
    CHECK(connection_ == connection);
    ++refusals;
    lastRpc = rpc;
    gone = true;
}

RpcRoute RpcBed::Sink::Route(ObjectHandle object, uint32 rpc) noexcept {
    ++bed_->calls;
    bed_->last = {.drop = bed_->sender.Check(object, rpc)};
    return bed_->last.drop == NetRpcDrop::None ? RpcRoute::Remote : RpcRoute::Dropped;
}

void RpcBed::Sink::Submit(ObjectHandle object, uint32 rpc,
                          Span<const void* const> arguments) noexcept {
    bed_->last = bed_->sender.Submit(object, rpc, arguments, bed_->now, &bed_->client.stats);
}

void RpcBed::Sink::Fail(ObjectHandle, uint32, ErrorCode error) noexcept {
    CHECK(error == ErrorCode::OutOfMemory);
    bed_->last = {.drop = NetRpcDrop::NoMemory};
}

} // namespace rocks::net::test
