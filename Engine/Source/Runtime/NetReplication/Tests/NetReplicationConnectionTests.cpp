#include "NetReplicationTestSupport.h"

#include <Base/InitializerList.h>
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

struct Sender final : public NetConnectionClient {
    explicit Sender(ServerSide& side) noexcept : server(side) {
    }

    void OnStateChanged(NetConnection&, NetConnectionState state) noexcept override {
        if (state == NetConnectionState::Open) {
            auto added = server.replication.AddConnection();
            REQUIRE(added);
            connection = added.Value();
        } else if (state == NetConnectionState::Closed) {
            closed = true;
            server.replication.RemoveConnection(connection);
        }
    }

    bool WriteFrames(NetConnection&, NetPacketWriter& packet) noexcept override {
        return server.replication.WriteState(connection, packet, server.context);
    }

    void OnPacketFate(NetConnection&, const NetPacketFate& fate) noexcept override {
        server.replication.OnPacketFate(connection, fate);
    }

    ServerSide& server;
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
        if (++frames % 7 == 0) {
            return NetFrameOutcome::Retry;
        }

        if (auto read = client.replication.ReadState(reader, client.context); !read) {
            return read.Error() == ErrorCode::OutOfMemory ? NetFrameOutcome::Retry
                                                          : NetFrameOutcome::Rejected;
        }

        return NetFrameOutcome::Accepted;
    }

    ClientSide& client;
    uint32 frames = 0;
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
        for (int32 value = 0; value < 400; ++value) {
            REQUIRE(server.Get(huge).order.TryPushBack(value));
        }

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

            server.Pass();
            bed.Step();
        }

        REQUIRE(sender.connection != 0);
        CHECK(server.stats.Total(StatReplOversize) == 1);
        CHECK(!server.replication.IsSettled(sender.connection));
        CHECK(client.replication.ObjectCount() == Count);
        while (server.Get(huge).order.Size() > 3) {
            REQUIRE(server.Get(huge).order.TryRemoveAt(server.Get(huge).order.Size() - 1));
        }

        server.Pass();
        CHECK(
            bed.RunUntil([&]() noexcept { return server.replication.IsSettled(sender.connection); },
                         10 * TicksPerSecond));
        CHECK(HasConverged(server, client, sender.connection, ids));
        CHECK(receiver.frames > 7 && !sender.closed);
        NetConnection* connection = bed.ClientConnection(0);
        REQUIRE(connection != nullptr);
        CHECK(connection->Stats().Total(StatConnViolations) == 0);
    }
}

} // namespace net_replication_connection_tests_file
} // namespace rocks::net::test
