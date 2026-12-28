#include "NetWorldReceiverTestSupport.h"

#include <Core/Move.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetServerLevels.h>
#include <NetTransport/NetFrameReader.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

namespace rocks::net::test {

namespace {

constexpr double ReceiverStep = 1.0 / 60.0;

// 서버의 신뢰 메시지를 바로 읽힌다.
class DirectMessages final : public NetMessageSender {
public:
    DirectMessages(ClientWorld& client, Allocator& allocator) noexcept
        : client_(client), delivered(allocator) {
    }

    Result<uint32> TrySendMessage(Span<const uint8> message) noexcept override {
        const auto read = client_.receiver->ReadMessage(message, nullptr);
        if (!read) {
            error = read.Error();
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }

        CHECK(delivered.TryPushBack(++next_));
        return Result<uint32>::Success(next_);
    }

    NetMessageRoom MessageRoom() const noexcept override {
        return NetMessageRoom{.now = NetMaxReliableMessageBytes,
                              .largest = NetMaxReliableMessageBytes};
    }

private:
    ClientWorld& client_;
    uint32 next_ = 0;

public:
    Array<uint32> delivered;
    ErrorCode error = ErrorCode::None;
};

// 클라이언트가 알리는 레벨을 바로 읽힌다.
class DirectReports final : public NetMessageSender {
public:
    DirectReports(ServerWorld& server, uint32 connection) noexcept
        : server_(server), connection_(connection) {
    }

    Result<uint32> TrySendMessage(Span<const uint8> message) noexcept override {
        NetFrameOutcome read = NetFrameOutcome::Retry;
        // 메모리가 모자라면 서버가 반영한 데부터 같은 메시지를 다시 읽는다.
        for (uint32 round = 0; round < 3 && read == NetFrameOutcome::Retry; ++round) {
            read = server_.Server().Levels().ReadReport(connection_, message, nullptr);
        }

        CHECK(read == NetFrameOutcome::Accepted);
        return Result<uint32>::Success(++next_);
    }

    NetMessageRoom MessageRoom() const noexcept override {
        return NetMessageRoom{.now = NetMaxReliableMessageBytes,
                              .largest = NetMaxReliableMessageBytes};
    }

private:
    ServerWorld& server_;
    uint32 connection_;
    uint32 next_ = 0;
};

} // namespace

void MarkField(World& world, ObjectHandle object, StringView name) noexcept {
    auto type = world.Objects().AcquireType(world.Access(), object);
    REQUIRE(type);
    uint32 marked = 0;
    for (const FieldSchema& field : type.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == name) {
            CHECK(world.Objects().MarkNetDirty(world.Access(), object, field.id));
            ++marked;
        }
    }

    CHECK(marked == 1);
}

void SetScore(World& world, ObjectHandle actor, int32 score) noexcept {
    auto borrow = world.Objects().Resolve<world_fixture::ReplicatedActor>(world.Access(), actor);
    REQUIRE(borrow);
    auto value = borrow.Value().Get();
    REQUIRE(value);
    value.Value()->score = score;
    MarkField(world, actor, "score");
}

int32 ScoreOf(World& world, ObjectHandle actor) noexcept {
    auto borrow = world.Objects().Resolve<world_fixture::ReplicatedActor>(world.Access(), actor);
    CHECK(borrow);
    return borrow ? borrow.Value().Get().Value()->score : -1;
}

ClientWorld::ClientWorld(bool playing, Span<const WorldSubsystemType> subsystems,
                         WorldTypes set) noexcept
    : types(allocator), modules(types, allocator), typeSet(types, modules, allocator, set) {
    REQUIRE(names.Initialize());
    WorldDesc desc;
    desc.name = "Client";
    desc.context = {0x4e57523200000000ull, 1};
    desc.timeStep = {ReceiverStep, 0.25, 8};
    desc.objects.names = &names;
    desc.subsystems = subsystems;
    auto made = UniquePtr<World>::TryMake(allocator, objects, types, desc);
    REQUIRE(made);
    world = Move(made.Value());
    world->SetHasAuthority(false);
    REQUIRE(world->Initialize());
    if (playing) {
        REQUIRE(world->BeginPlay());
    }

    Open({});
}

ClientWorld::~ClientWorld() {
    objects.DisableFailure();
    receiver.Reset();
    if (world) {
        CHECK(world->Shutdown());
    }

    world.Reset();
    CHECK(names.Shutdown());
}

void ClientWorld::Open(const NetClientReplicationDesc& desc) noexcept {
    receiver.Reset();
    auto receives = UniquePtr<NetWorldReceiver>::TryMake(NetAllocator(), *world);
    REQUIRE(receives);
    REQUIRE(receives.Value()->TryOpen(desc));
    receiver = Move(receives.Value());
}

void ClientWorld::Frame() noexcept {
    CHECK(world->Tick(ReceiverStep));
    nowNs += static_cast<uint64>(ReceiverStep * 1e9);
}

bool ClientWorld::HasAuthority(ObjectHandle actor) noexcept {
    auto authority =
        world->With<Actor>(actor, [](Actor& value) noexcept { return value.HasAuthority(); });
    CHECK(authority);
    return authority && authority.Value();
}

OtherClient::OtherClient(ServerWorld& server, Span<const WorldSubsystemType> subsystems,
                         WorldTypes set) noexcept
    : server(server), client(true, subsystems, set), connection(server.Connect()) {
}

void OtherClient::Receive() noexcept {
    if (takesMessages) {
        DirectReports reports(server, connection);
        client.receiver->SendLevelReports(reports, true);
    }

    for (bool more = true; more;) {
        HeldPacket packet;
        more = server.replication->WriteState(connection, packet.writer);
        NetFrameReader frames(packet.writer.Body());
        NetFrameView frame;
        while (frames.Next(frame)) {
            NetBitReader reader(frame.content);
            CHECK(client.receiver->ReadState(reader, nullptr));
        }

        NetPacketFate fate;
        fate.number = ++packet_;
        fate.delivered = true;
        fate.eliciting = true;
        fate.items = packet.writer.Items();
        server.Server().OnPacketFate(connection, fate);
        if (takesMessages) {
            DirectMessages messages(client, server.allocator);
            server.replication->SendMessages(connection, messages);
            for (const uint32 sequence : messages.delivered) {
                server.Server().OnMessageDelivered(connection, sequence);
            }

            CHECK(messages.error == ErrorCode::None);
            more = more || !messages.delivered.IsEmpty();
        }
    }

    client.receiver->Settle(nullptr, client.nowNs);
}

WorldLink::WorldLink(bool playing, Span<const WorldSubsystemType> subsystems, WorldSaveSource* save,
                     const NetServerReplicationDesc& desc, WorldTypes set) noexcept
    : server(desc, true, subsystems, set, save), client(playing, subsystems, set) {
    connection = server.Connect();
}

bool WorldLink::Exchange() noexcept {
    if (sendsMessages) {
        DirectReports reports(server, connection);
        client.receiver->SendLevelReports(reports, true);
    }

    server.Send();
    bool complete = true;
    for (uint32 round = 0; round < 1'000; ++round) {
        HeldPacket packet;
        const bool more = server.replication->WriteState(connection, packet.writer);
        const bool lost = loss != nullptr && loss->NextUInt32Below(100) < lossPercent;
        const bool accepted = Resolve(packet, !lost) || lost;

        DirectMessages messages(client, server.allocator);
        if (sendsMessages) {
            server.replication->SendMessages(connection, messages);
        }

        for (const uint32 sequence : messages.delivered) {
            server.Server().OnMessageDelivered(connection, sequence);
        }

        complete = complete && accepted && messages.error == ErrorCode::None;
        if (!complete || (!more && messages.delivered.IsEmpty())) {
            break;
        }
    }

    client.receiver->Settle(nullptr, client.nowNs);
    return complete;
}

bool WorldLink::HoldSome(HeldPacket& packet) noexcept {
    server.Send();
    return server.replication->WriteState(connection, packet.writer);
}

void WorldLink::Hold(HeldPacket& packet) noexcept {
    CHECK(!HoldSome(packet));
}

bool WorldLink::Resolve(HeldPacket& packet, bool arrives) noexcept {
    bool accepted = arrives;
    NetFrameReader frames(packet.writer.Body());
    NetFrameView frame;
    while (arrives && frames.Next(frame)) {
        NetBitReader reader(frame.content);
        if (auto read = client.receiver->ReadState(reader, nullptr); !read) {
            accepted = false;
            error = read.Error() != ErrorCode::OutOfMemory ? read.Error() : error;
        }
    }

    CHECK(!frames.HasFailed());
    NetPacketFate fate;
    fate.number = ++packet_;
    fate.delivered = accepted;
    fate.eliciting = true;
    fate.items = packet.writer.Items();
    server.Server().OnPacketFate(connection, fate);
    return accepted;
}

bool WorldLink::Step() noexcept {
    server.Frame();
    client.Frame();
    return Exchange();
}

} // namespace rocks::net::test
