#include "NetReplicationTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetTestFixtures/NetConnectionBed.h>
#include <NetTransport/NetTransportStats.h>

// 복제를 실제 연결 위에서 잇는 시험이다. 암호화, ACK, 손실 판정, 장부가 모두 실제와 같다.
namespace rocks::net::test {
namespace net_replication_connection_tests_file {

using namespace reflection_fixture;

constexpr uint32 TicksPerSecond = 60;

NetObjectId Register(ServerSide& server, ObjectHandle root) noexcept {
    auto id = server.replication.Register({.root = root}, server.context);
    CHECK(id);
    return id ? id.Value() : NetObjectId{};
}

struct Sender final : public NetConnectionClient, public NetMessageSender {
    explicit Sender(ServerSide& side) noexcept : server(side) {
    }

    void OnStateChanged(NetConnection& target, NetConnectionState state) noexcept override {
        if (state == NetConnectionState::Open) {
            auto added = server.replication.AddConnection(target.NextPacketNumber());
            REQUIRE(added);
            connection = added.Value();
            link = &target;
        } else if (state == NetConnectionState::Closed) {
            closed = true;
            link = nullptr;
            server.replication.RemoveConnection(connection);
        }
    }

    bool WriteFrames(NetConnection&, NetPacketWriter& packet, uint32 worker) noexcept override {
        return server.replication.WriteStateAs(worker, connection, packet, server.context);
    }

    void OnPacketFate(NetConnection&, const NetPacketFate& fate) noexcept override {
        server.replication.OnPacketFate(connection, fate);
    }

    void OnMessageDelivered(NetConnection&, uint32 sequence) noexcept override {
        server.replication.OnMessageDelivered(connection, sequence);
    }

    Result<uint32> TrySendMessage(Span<const uint8> message,
                                  const NetMessageOptions& options) noexcept override {
        return link != nullptr ? link->TrySendMessage(message, options)
                               : Result<uint32>::Failure(ErrorCode::NotReady);
    }

    NetMessageRoom MessageRoom() const noexcept override {
        return link != nullptr ? link->MessageRoom() : NetMessageRoom{};
    }

    void SendLargeRecords() noexcept {
        server.replication.FinishWrites(server.context.stats); // 앞 송신의 것이다
        if (link != nullptr) {
            (void)server.replication.SendLargeRecords(connection, *this, server.context);
        }
    }

    ServerSide& server;
    NetConnection* link = nullptr;
    uint32 connection = 0;
    bool closed = false;
};

struct Receiver final : public NetConnectionClient {
    explicit Receiver(ClientSide& side) noexcept : client(side) {
    }

    NetFrameOutcome OnFrame(NetConnection&, NetFrameKind kind,
                            NetBitReader& reader) noexcept override {
        CHECK(kind == NetFrameKind::State);
        // 메모리가 없어 받지 못한 것처럼 한다.
        return ++frames % 7 == 0 ? NetFrameOutcome::Retry
                                 : OutcomeOf(client.replication.ReadState(reader, client.context));
    }

    NetFrameOutcome OnMessage(NetConnection&, Span<const uint8> message) noexcept override {
        if (message[0] != NetLargeRecordMessageKind) {
            ++others;
            return NetFrameOutcome::Accepted;
        }

        return ++messages % 3 == 1
                   ? NetFrameOutcome::Retry
                   : OutcomeOf(client.replication.ReadMessage(message, client.context));
    }

    static NetFrameOutcome OutcomeOf(const Result<void>& read) noexcept {
        if (read) {
            return NetFrameOutcome::Accepted;
        }

        return read.Error() == ErrorCode::OutOfMemory ? NetFrameOutcome::Retry
                                                      : NetFrameOutcome::Rejected;
    }

    ClientSide& client;
    uint32 frames = 0;
    uint32 messages = 0;
    uint32 others = 0; // 다른 계층의 것이다
};

TEST(NetReplication_ConvergesOverRealConnections) {
    ReplicationTypes types;
    for (const NetSimulationPreset preset :
         {NetSimulationPreset::None, NetSimulationPreset::Average}) {
        ServerSide server(types);
        ClientSide client(types);
        Sender sender(server);
        Receiver receiver(client);
        NetConnectionBed bed;
        NetConnectionBedDesc desc;
        desc.seed = 6102;
        desc.conditions = NetSimulationPresetConditions(preset);
        REQUIRE(bed.TryInitialize(desc, sender, receiver));
        REQUIRE(bed.TryConnectAll());

        // 가장 앞에 어느 패킷에도 들어가지 않는 객체가 있다.
        auto huge = server.Make<ReplicatedInventory>();
        const auto grow = [&](int32 count) noexcept {
            for (int32 value = 0; value < count; ++value) {
                REQUIRE(server.Get(huge).order.TryPushBack(value));
            }
        };
        grow(400);

        constexpr usize Count = 60;
        RootRef<ReplicatedWriter> roots[Count];
        NetObjectId ids[Count + 1];
        ids[Count] = Register(server, huge.Handle());
        for (usize index = 0; index < Count; ++index) {
            roots[index] = server.Make<ReplicatedWriter>();
            ids[index] = Register(server, roots[index].Handle());
        }

        for (int32 tick = 0; tick < 240; ++tick) {
            for (usize index = static_cast<usize>(tick) % 5; index < Count; index += 5) {
                REQUIRE(server.Get(roots[index]).SetSpeed(tick));
            }

            // 메시지가 가는 동안에도 바뀐다.
            if (tick % 40 == 0) {
                REQUIRE(server.Get(huge).order.TryPushBack(tick));
            }

            server.Pass();
            sender.SendLargeRecords();
            bed.Step();
        }

        REQUIRE(sender.connection != 0);
        CHECK(server.stats.Total(StatReplOversize) == 0);
        CHECK(client.replication.ObjectCount() == Count + 1);
        grow(400); // 갱신도 크다
        server.Pass();
        CHECK(bed.RunUntil(
            [&]() noexcept {
                sender.SendLargeRecords();
                return server.replication.IsSettled(sender.connection);
            },
            10 * TicksPerSecond));
        CHECK(server.stats.Total(StatReplLargeRecords) == 2 && receiver.messages >= 3);
        CHECK(HasConverged(server, client, sender.connection, ids));
        CHECK(receiver.frames > 7 && !sender.closed);
        NetConnection* connection = bed.ClientConnection(0);
        REQUIRE(connection != nullptr);
        CHECK(connection->Stats().Total(StatConnViolations) == 0);
    }
}

// 다른 계층의 메시지가 밀려 있어도 큰 레코드 때문에 연결이 닫히지 않는다.
TEST(NetReplication_LargeRecordsLeaveRoomForOtherMessages) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    Sender sender(server);
    Receiver receiver(client);
    NetConnectionBed bed;
    NetConnectionBedDesc desc;
    desc.connection.reliable.maxQueuedBytes = 60'000;
    REQUIRE(bed.TryInitialize(desc, sender, receiver));
    REQUIRE(bed.TryConnectAll());
    REQUIRE(bed.RunUntil([&]() noexcept { return sender.link != nullptr; }, 5 * TicksPerSecond));
    constexpr usize Count = 6;
    RootRef<ReplicatedInventory> roots[Count];
    NetObjectId ids[Count];
    for (usize index = 0; index < Count; ++index) {
        roots[index] = server.Make<ReplicatedInventory>();
        for (int32 key = 0; key < 1000; ++key) {
            String label(types.allocator);
            REQUIRE(label.TryAssign("0123456789abcdef"));
            REQUIRE(server.Get(roots[index]).labels.InsertOrAssign(key * 100'000, Move(label)));
        }

        ids[index] = Register(server, roots[index].Handle());
    }

    // 게임이 메시지를 계속 보낸다. 큰 레코드 하나는 20 KB쯤이고 대기열의 절반은 30 KB다.
    const uint8 other[4000] = {};
    uint32 sent = 0;
    const bool settled = bed.RunUntil(
        [&]() noexcept {
            if (sent < 200 && sender.link != nullptr && sender.link->MessageRoom().now > 0) {
                CHECK(sender.link->TrySendMessage(Span<const uint8>(other)));
                ++sent;
            }

            server.Pass();
            sender.SendLargeRecords();
            return sent == 200 && server.replication.IsSettled(sender.connection);
        },
        120 * TicksPerSecond);
    CHECK((settled && !sender.closed));
    CHECK(server.stats.Total(StatReplLargeWaiting) > 0);
    CHECK(server.stats.Total(StatReplOversize) == 0);
    CHECK(server.stats.Total(StatReplLargeRecords) == Count);
    CHECK(HasConverged(server, client, sender.connection, ids));
}

} // namespace net_replication_connection_tests_file
} // namespace rocks::net::test
