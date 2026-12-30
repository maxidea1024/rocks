#include "NetLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/Test.h>

// 연결의 초기 집합이다(Docs/Design/GameNetworking 6.68절). 찍은 것은 어떤 길로 끝나도 빠져야 한다.
// 하나라도 남으면 그 접속자는 시작하지 못한다. 길이 섞인 경우는 NetReplicationConvergenceTests와
// NetLevelRandomTests가 본다.
namespace rocks::net::test::net_replication_sync_tests_file {

using namespace reflection_fixture;

namespace {

uint32 Connect(ServerSide& server) noexcept {
    auto connection = server.replication.AddConnection(0);
    CHECK(connection);
    return connection ? connection.Value() : 0;
}

NetObjectId Register(ServerSide& server, const NetObjectDesc& desc) noexcept {
    auto id = server.replication.Register(desc, server.context);
    CHECK(id);
    return id ? id.Value() : NetObjectId{};
}

bool Is(const NetInitialSync& sync, uint32 objects, uint32 remaining, uint32 blocked = 0) noexcept {
    return sync.objects == objects && sync.remaining == remaining && sync.blocked == blocked;
}

} // namespace

TEST(NetInitialSync_WaitsForWhatWasThere) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    NetServerReplication& replication = server.replication;
    const uint32 connection = Connect(server);
    CHECK(Is(replication.InitialSyncOf(connection), 0, 0));
    CHECK(Is(replication.InitialSyncOf(connection + 1), 0, 0));
    replication.BeginInitialSync(connection + 1); // 없는 연결이다

    auto first = server.Make<ReplicatedWriter>();
    auto second = server.Make<ReplicatedWriter>();
    auto model = server.Make<ReplicatedModel>();
    (void)Register(server, {.root = first.Handle()});
    (void)Register(server, {.root = second.Handle()});
    (void)Register(server, {.root = model.Handle()});
    server.Pass();
    replication.BeginInitialSync(connection);
    CHECK(Is(replication.InitialSyncOf(connection), 3, 3));
    StringBuilder<> text(types.allocator);
    CHECK(replication.DescribeInitialSync(connection, text));
    CHECK((text.View().Contains("2 ") && text.View().Contains("ReplicatedWriter") &&
           text.View().Contains("1 ") && text.View().Contains("ReplicatedModel")));

    // 뒤에 생긴 것은 세지 않는다. 잃은 것은 받은 것이 아니다.
    TestPacket packet;
    WritePacket(server, connection, packet, 1200);
    CHECK(packet.itemCount == 3);
    CHECK(Is(replication.InitialSyncOf(connection), 3, 3));
    Resolve(server, connection, packet, false);
    CHECK(Is(replication.InitialSyncOf(connection), 3, 3));
    auto late = server.Make<ReplicatedWriter>();
    const NetObjectId lateId = Register(server, {.root = late.Handle()});
    server.Pass();
    WritePacket(server, connection, packet, 1200);
    CHECK(packet.itemCount == 4);
    CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
    CHECK(Is(replication.InitialSyncOf(connection), 3, 3)); // 아직 확인이 오지 않았다
    Resolve(server, connection, packet, true);
    CHECK(Is(replication.InitialSyncOf(connection), 3, 0));
    CHECK(client.replication.ObjectCount() == 4);
    text.Clear();
    CHECK(replication.DescribeInitialSync(connection, text));
    CHECK(text.View().IsEmpty());

    // 이미 받은 것은 바뀌어도 다시 기다리지 않는다. 새로 찍으면 새로 센다.
    CHECK(server.Get(first).SetSpeed(5));
    server.Pass();
    replication.BeginInitialSync(connection);
    CHECK(Is(replication.InitialSyncOf(connection), 0, 0));
    replication.Resend(connection, lateId); // 처음부터 다시 보낸다
    replication.BeginInitialSync(connection);
    CHECK(Is(replication.InitialSyncOf(connection), 1, 1));
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(Is(replication.InitialSyncOf(connection), 1, 0));
}

// 찍은 뒤에 갈 까닭이 없어지는 길마다 빠진다. sent면 이미 날아가고 있다.
TEST(NetInitialSync_ObjectsMayStopMattering) {
    enum class Way : uint8 {
        Unregister,
        Stop,
        Leave,
        Pause,
        Lost
    };
    for (const bool sent : {false, true}) {
        for (const Way way : {Way::Unregister, Way::Stop, Way::Leave, Way::Pause, Way::Lost}) {
            ReplicationTypes types;
            ServerSide server(types);
            ClientSide client(types);
            NetServerReplication& replication = server.replication;
            const uint32 connection = Connect(server);
            auto near = replication.AddGroup("Near");
            REQUIRE(near);
            REQUIRE(replication.SetGroupMember(near.Value(), connection, true));
            auto root = server.Make<ReplicatedWriter>();
            const NetObjectId id = Register(server, {.root = root.Handle(),
                                                     .keepWhenOutOfScope = way == Way::Pause,
                                                     .group = near.Value()});
            server.Pass();
            TestPacket packet;
            if (sent) {
                WritePacket(server, connection, packet);
                CHECK(packet.itemCount == 1);
            }

            replication.BeginInitialSync(connection);
            CHECK(Is(replication.InitialSyncOf(connection), 1, 1));
            switch (way) {
            case Way::Unregister:
                replication.Unregister(id);
                break;
            case Way::Stop:
                replication.StopReplication(id, server.context);
                break;
            case Way::Leave:
            case Way::Pause:
                REQUIRE(replication.SetGroupMember(near.Value(), connection, false));
                break;
            case Way::Lost:
                root.Reset();
                REQUIRE(server.registry.Collect(server.access));
                (void)replication.BeginPass(++server.tick, server.context);
                break;
            }

            // 복제를 끊은 것은 이미 보낸 연결에 마지막 값까지 간다. 나머지는 바로 빠진다.
            const uint32 left = way == Way::Stop && sent ? 1 : 0;
            CHECK(Is(replication.InitialSyncOf(connection), 1, left));
            if (sent) {
                CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
                Resolve(server, connection, packet, true);
            }

            for (uint32 round = 0; round < 3; ++round) {
                (void)replication.BeginPass(++server.tick, server.context);
                (void)Deliver(server, client, connection);
            }

            CHECK(Is(replication.InitialSyncOf(connection), 1, 0));

            // 범위에 돌아온 것은 새로 온 것이다.
            if (way == Way::Leave || way == Way::Pause) {
                REQUIRE(replication.SetGroupMember(near.Value(), connection, true));
                CHECK(Is(replication.InitialSyncOf(connection), 1, 0));
            }
        }
    }
}

TEST(NetInitialSync_ObjectsThatCannotBeSentAreNotAwaited) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    NetServerReplication& replication = server.replication;
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedInventory>();
    for (int32 value = 0; value < 900; ++value) {
        REQUIRE(server.Get(root).order.TryPushBack(value));
    }

    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    replication.BeginInitialSync(connection);
    CHECK(Is(replication.InitialSyncOf(connection), 1, 1));
    LogCounter logs(types.allocator);
    TestMessages messages(types.allocator);
    messages.failure = ErrorCode::InvalidArgument; // 메시지로도 보낼 수 없는 크기다
    TestPacket packet;
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    CHECK(Is(replication.InitialSyncOf(connection), 1, 1));
    CHECK(replication.SendLargeRecords(connection, messages, server.context) == 0);
    CHECK(Is(replication.InitialSyncOf(connection), 1, 0, 1));
    CHECK(logs.errors == 1);

    // 찍기 전에 이미 막혔던 것도 세어 알린다.
    replication.BeginInitialSync(connection);
    CHECK(Is(replication.InitialSyncOf(connection), 0, 0, 1));
    CHECK(!replication.HasOrAwaits(connection, id));

    // 작아져서 갔으면 없는 것이 아니다. 그래도 다시 기다리지는 않는다.
    messages.failure = ErrorCode::None;
    auto& order = server.Get(root).order;
    while (order.Size() > 400) {
        REQUIRE(order.TryRemoveAt(order.Size() - 1));
    }

    server.Pass();
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    CHECK(replication.SendLargeRecords(connection, messages, server.context) == 1);
    CHECK((Is(replication.InitialSyncOf(connection), 0, 0) &&
           replication.HasOrAwaits(connection, id)));
    CHECK(messages.DeliverNext(server, client, connection));
    CHECK(Is(replication.InitialSyncOf(connection), 0, 0));

    // 한 번 받은 뒤의 변경이 막힌 것은 상대가 옛 상태로 갖고 있다.
    messages.failure = ErrorCode::InvalidArgument;
    for (int32 value = 400; value < 900; ++value) {
        REQUIRE(server.Get(root).order.TryPushBack(value));
    }

    server.Pass();
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    CHECK(replication.SendLargeRecords(connection, messages, server.context) == 0);
    CHECK((logs.errors == 2 && !replication.IsSettled(connection)));
    CHECK((Is(replication.InitialSyncOf(connection), 0, 0) &&
           replication.HasOrAwaits(connection, id)));
}

// 메시지로 가는 것은 상대가 그 메시지를 처리해야 받은 것이다.
TEST(NetInitialSync_LargeObjectsArriveWithTheirMessage) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    NetServerReplication& replication = server.replication;
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedInventory>();
    for (int32 value = 0; value < 400; ++value) {
        REQUIRE(server.Get(root).order.TryPushBack(value));
    }

    const NetObjectId id = Register(server, {.root = root.Handle()});
    CHECK((!replication.HasOrAwaits(connection + 1, id) &&
           !replication.HasOrAwaits(connection, NetObjectId{})));
    server.Pass();
    TestPacket packet;
    TestMessages messages(types.allocator);
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    replication.BeginInitialSync(connection);
    CHECK(replication.SendLargeRecords(connection, messages, server.context) == 1);
    CHECK(Is(replication.InitialSyncOf(connection), 1, 1));
    CHECK(messages.DeliverNext(server, client, connection));
    CHECK(Is(replication.InitialSyncOf(connection), 1, 0));
}

// 레벨의 번호가 날아가는 동안에도 찍을 수 있다. 도착하면 손대지 않은 것이 빠지고, 손댄 것은 상태를
// 받아야 빠진다.
TEST(NetInitialSync_CountsLevelsWhoseNumbersAreOnTheWay) {
    ReplicationTypes types;
    LevelRig rig(types);
    NetServerReplication& replication = rig.server.replication;
    ServerLevel& level = rig.Open(1, {.members = 6, .untouched = 0b010101});
    const uint32 serial = rig.Load(1, {.members = 6});
    (void)rig.Announce(2); // 서버에 없는 레벨은 보낼 것이 없다
    rig.Report();
    CHECK(rig.HearReport());
    CHECK((replication.Levels().IsReady(rig.connection) &&
           replication.Levels().HasUnsent(rig.connection)));
    rig.Speak();
    CHECK(!replication.Levels().HasUnsent(rig.connection));
    CHECK(!replication.Levels().HasUnsent(rig.connection + 1));
    replication.BeginInitialSync(rig.connection);
    CHECK(Is(replication.InitialSyncOf(rig.connection), 6, 6));

    // 번호가 도착하기 전에 끝난 것도 빠진다.
    replication.Unregister(rig.IdOf(1, 1));
    CHECK(Is(replication.InitialSyncOf(rig.connection), 6, 6));
    CHECK(rig.HearMessage());
    CHECK(Is(replication.InitialSyncOf(rig.connection), 6, 2));
    rig.Exchange(1);
    CHECK(Is(replication.InitialSyncOf(rig.connection), 6, 0));

    // 뒤에 켠 것은 기다리지 않는다.
    CHECK(!rig.AddLate(level, 100).IsNull());
    CHECK(replication.Levels().HasUnsent(rig.connection));
    CHECK(Is(replication.InitialSyncOf(rig.connection), 6, 0));
    rig.Exchange();
    CHECK(rig.StateOf(serial) == NetClientLevelState::Bound);
}

// 상대가 레벨을 내리면 그 안의 것을 더 기다리지 않는다.
TEST(NetInitialSync_UnloadedLevelsAreNotAwaited) {
    for (const bool bound : {false, true}) {
        ReplicationTypes types;
        LevelRig rig(types);
        NetServerReplication& replication = rig.server.replication;
        (void)rig.Open(1, {.members = 4});
        const uint32 serial = rig.Load(1, {.members = 4});
        rig.Report();
        CHECK(rig.HearReport());
        rig.Speak();
        replication.BeginInitialSync(rig.connection);
        if (bound) {
            CHECK(rig.HearMessage());
        }

        CHECK(Is(replication.InitialSyncOf(rig.connection), 4, 4));
        rig.Unload(serial);
        rig.Report();
        CHECK(rig.HearReport());
        CHECK(Is(replication.InitialSyncOf(rig.connection), 4, 0));
        rig.Exchange();
        CHECK(replication.AwaitingReuse() == 0);
    }
}

// 다른 연결의 것은 서로 무관하고, 떠난 연결의 번호를 쓰는 다음 연결은 새로 시작한다.
TEST(NetInitialSync_ConnectionsAreCountedApart) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    NetServerReplication& replication = server.replication;
    auto root = server.Make<ReplicatedWriter>();
    (void)Register(server, {.root = root.Handle()});
    const uint32 first = Connect(server);
    const uint32 second = Connect(server);
    server.Pass();
    replication.BeginInitialSync(first);
    replication.BeginInitialSync(second);
    CHECK(Deliver(server, client, first) == 1);
    CHECK((Is(replication.InitialSyncOf(first), 1, 0) &&
           Is(replication.InitialSyncOf(second), 1, 1)));
    replication.RemoveConnection(second);
    CHECK(Is(replication.InitialSyncOf(second), 0, 0));
    CHECK((Connect(server) == second && Is(replication.InitialSyncOf(second), 0, 0)));
}

} // namespace rocks::net::test::net_replication_sync_tests_file
