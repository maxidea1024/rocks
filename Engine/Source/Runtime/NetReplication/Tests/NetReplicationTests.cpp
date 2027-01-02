#include "NetReplicationTestSupport.h"

#include <Base/InitializerList.h>
#include <NetTransport/NetReliableChannel.h>
#include <TestSupport/NFailAllocator.h>

// 객체 레코드의 상태 기계와 State frame 시험이다(Docs/Design/GameNetworking 6.6·6.17·7.10절).
namespace rocks::net::test {
namespace net_replication_tests_file {

using namespace reflection_fixture;

NetObjectId Register(ServerSide& server, const NetObjectDesc& desc) noexcept {
    auto id = server.replication.Register(desc, server.context);
    CHECK(id);
    return id ? id.Value() : NetObjectId{};
}

uint32 Connect(ServerSide& server) noexcept {
    auto connection = server.replication.AddConnection(0);
    CHECK(connection);
    return connection ? connection.Value() : 0;
}

Span<const NetObjectId> One(const NetObjectId& id) noexcept {
    return Span<const NetObjectId>(&id, 1);
}

TEST(NetSchemaTable_NumbersFollowTheTypeIds) {
    ReplicationTypes types;
    CHECK(types.table.Count() == 17);
    for (uint32 number = 0; number < types.table.Count(); ++number) {
        CHECK(types.table.Find(types.table.At(number)->Type().Id()) == number);
    }

    CHECK(types.table.Find(Guid{1, 2}) == NetSchemaTable::NotFound);
    const SharedPtr<const NetTypeSchema> twice[] = {types.table.At(0), types.table.At(0)};
    auto rejected = NetSchemaTable::TryMake(twice);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    const SharedPtr<const NetTypeSchema> none[1];
    rejected = NetSchemaTable::TryMake(none);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
}

TEST(NetReplication_CreatesUpdatesAndDestroys) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    ReplicatedWriter& writer = server.Get(root);
    REQUIRE(writer.SetSpeed(7));
    const NetObjectId id = Register(server, {.root = root.Handle()});
    CHECK(id.Index() == 1 && server.replication.Find(root.Handle()) == id);
    CHECK(server.replication.RecordState(connection, id) == NetRecordState::Creating);

    // 첫 패스 전에는 상태가 없다.
    TestPacket packet;
    WritePacket(server, connection, packet);
    CHECK(packet.bytes == 0 && !packet.more);

    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(server.replication.RecordState(connection, id) == NetRecordState::Present);
    CHECK(client.host.spawned == 1 && client.host.finished == 1 && !client.host.lastOwned);
    ReplicatedWriter* copy = client.Get<ReplicatedWriter>(id);
    REQUIRE(copy != nullptr);
    CHECK(copy->speed == 7 && client.replication.Find(id) == copy->Handle());
    CHECK(server.replication.IsSettled(connection));

    // 바뀐 필드만 간다.
    REQUIRE(writer.SetGold(3));
    server.Pass();
    WritePacket(server, connection, packet);
    CHECK(packet.bytes != 0 && packet.bytes < TestLeadingBytes + 24 && packet.itemCount == 1);
    CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
    Resolve(server, connection, packet, true);
    CHECK(copy->gold == 3 && copy->speed == 7);
    CHECK(HasConverged(server, client, connection, One(id)));
    server.Pass();
    CHECK(Deliver(server, client, connection) == 0);

    server.replication.Unregister(id);
    CHECK(server.replication.ObjectCount() == 0 && server.replication.AwaitingReuse() == 1);
    CHECK(server.replication.Find(root.Handle()).IsNull());
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(server.replication.AwaitingReuse() == 0 && client.replication.ObjectCount() == 0);
    CHECK(client.host.destroyed == 1 && client.host.lastReason == NetDestroyReason::Destroyed);
    CHECK(client.replication.Store().Count() == 0);
    server.replication.Unregister(id); // 옛 번호
    CHECK(server.replication.IsSettled(connection));
}

TEST(NetReplication_SubobjectsTravelWithTheirRoot) {
    ReplicationTypes types;
    ServerSide server(types, {.recordGuards = true});
    ClientSide client(types, {.recordGuards = true});
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedInventory>();
    auto first = server.Make<ReplicatedWriter>();
    auto second = server.Make<ReplicatedWriter>();
    const NetBasePart subobjects[] = {{.object = first.Handle()}, {.object = second.Handle()}};
    REQUIRE(server.Get(root).order.TryPushBack(4));
    REQUIRE(server.Get(second).SetSpeed(9));
    const NetObjectId id =
        Register(server, {.root = root.Handle(), .subobjects = subobjects, .owner = connection});
    CHECK(server.replication.Find(second.Handle()) == id);
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.host.lastOwned);
    ReplicatedWriter* copy = client.Get<ReplicatedWriter>(id, 2);
    REQUIRE(copy != nullptr);
    CHECK(copy->speed == 9 && client.Get<ReplicatedInventory>(id)->order[0] == 4);

    // subobject만 바뀌어도 루트의 레코드로 간다.
    REQUIRE(server.Get(second).SetSpeed(10));
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(copy->speed == 10 && HasConverged(server, client, connection, One(id)));

    auto again = server.replication.Register({.root = first.Handle()}, server.context);
    CHECK(!again && again.Error() == ErrorCode::AlreadyExists);
    server.replication.Unregister(id);
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.replication.Store().Count() == 0);
}

TEST(NetReplication_LostRecordsAreSentAgain) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    ReplicatedWriter& writer = server.Get(root);
    const NetObjectId id = Register(server, {.root = root.Handle()});
    REQUIRE(writer.SetSpeed(1));
    server.Pass();
    TestPacket packets[3];

    // 생성이 사라지면 그 사이의 값까지 담아 다시 보낸다. 결말을 알기 전에는 기다린다.
    WritePacket(server, connection, packets[0]);
    REQUIRE(writer.SetSpeed(2));
    server.Pass();
    WritePacket(server, connection, packets[1]);
    CHECK(packets[0].bytes != 0 && packets[1].bytes == 0);
    Resolve(server, connection, packets[0], false);
    CHECK(server.replication.RecordState(connection, id) == NetRecordState::Creating);
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.Get<ReplicatedWriter>(id)->speed == 2);

    // 앞의 갱신이 사라지고 뒤의 갱신은 도착했다.
    REQUIRE(writer.SetSpeed(3));
    server.Pass();
    WritePacket(server, connection, packets[0]);
    REQUIRE(writer.SetGold(4));
    server.Pass();
    WritePacket(server, connection, packets[1]);
    CHECK(ReadPacket(client, packets[1].Body()) == ErrorCode::None);
    CHECK(client.Get<ReplicatedWriter>(id)->speed == 2);
    Resolve(server, connection, packets[0], false);
    WritePacket(server, connection, packets[2]); // 뒤 패킷의 결말을 기다리지 않는다
    REQUIRE(packets[2].bytes != 0);
    CHECK(ReadPacket(client, packets[2].Body()) == ErrorCode::None);
    Resolve(server, connection, packets[1], true);
    Resolve(server, connection, packets[2], true);
    CHECK(Deliver(server, client, connection) == 0);
    CHECK(HasConverged(server, client, connection, One(id)));
    CHECK(server.replication.IsSettled(connection));

    // 확정의 순서가 바뀌어도 멈추지 않는다.
    for (int32 step = 0; step < 2; ++step) {
        REQUIRE(writer.SetSpeed(20 + step));
        server.Pass();
        WritePacket(server, connection, packets[step]);
        CHECK(ReadPacket(client, packets[step].Body()) == ErrorCode::None);
    }

    Resolve(server, connection, packets[1], true);
    Resolve(server, connection, packets[0], true);
    CHECK(Deliver(server, client, connection) == 1); // 한 번 더 싣는다
    CHECK(server.replication.IsSettled(connection));
    CHECK(HasConverged(server, client, connection, One(id)));
    CHECK(server.replication.Traffic(types.table.Find(TypeIdOf<ReplicatedWriter>())).resent == 2);
}

TEST(NetReplication_ConfirmedRangesAreNotSentAgain) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    TestPacket packets[3];
    for (int32 step = 0; step < 3; ++step) {
        REQUIRE(server.Get(root).SetSpeed(step + 1));
        server.Pass();
        WritePacket(server, connection, packets[step]);
        REQUIRE(packets[step].bytes != 0);
        if (step == 1) {
            Resolve(server, connection, packets[0], false); // 셋째는 처음부터 다시 싣는다
        }
    }

    Resolve(server, connection, packets[1], false);
    CHECK(ReadPacket(client, packets[2].Body()) == ErrorCode::None);
    Resolve(server, connection, packets[2], true);
    CHECK(Deliver(server, client, connection) == 0);
    CHECK(server.replication.IsSettled(connection));
    CHECK(HasConverged(server, client, connection, One(id)));
}

TEST(NetReplication_CreatesThatArriveTwiceUpdate) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    TestPacket packet;
    WritePacket(server, connection, packet);
    CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
    Resolve(server, connection, packet, false); // ACK가 사라졌다
    REQUIRE(server.Get(root).SetSpeed(5));
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.host.spawned == 1 && client.host.destroyed == 0);
    CHECK(client.Get<ReplicatedWriter>(id)->speed == 5);
    CHECK(client.stats.Total(StatReplCreateReplaced) == 0);
}

TEST(NetReplication_DestroyedWhileCreating) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);

    // 한 번도 나가지 않았으면 알릴 것이 없다.
    auto unseen = server.Make<ReplicatedWriter>();
    const NetObjectId unseenId = Register(server, {.root = unseen.Handle()});
    server.replication.Unregister(unseenId);
    CHECK(server.replication.AwaitingReuse() == 0);
    server.Pass();
    CHECK(Deliver(server, client, connection) == 0);

    // 나간 생성은 도착했을 수 있다.
    for (const bool arrived : {false, true}) {
        auto root = server.Make<ReplicatedWriter>();
        const NetObjectId id = Register(server, {.root = root.Handle()});
        server.Pass();
        TestPacket create;
        WritePacket(server, connection, create);
        REQUIRE(create.bytes != 0);
        if (arrived) {
            CHECK(ReadPacket(client, create.Body()) == ErrorCode::None);
        }

        server.replication.Unregister(id);
        CHECK(server.replication.RecordState(connection, id) == NetRecordState::Destroying);
        TestPacket destroy;
        WritePacket(server, connection, destroy);
        REQUIRE(destroy.bytes != 0);
        Resolve(server, connection, create, arrived); // 옛 회차
        CHECK(server.replication.RecordState(connection, id) == NetRecordState::Destroying);
        Resolve(server, connection, destroy, false);
        CHECK(server.replication.AwaitingReuse() == 1);
        CHECK(Deliver(server, client, connection) == 1);
        CHECK(server.replication.AwaitingReuse() == 0 && client.replication.ObjectCount() == 0);
        CHECK(server.replication.IsSettled(connection));
    }

    CHECK(client.stats.Total(StatReplDestroyUnknown) == 1);
}

TEST(NetReplication_SlotsWaitForEveryConnection) {
    ReplicationTypes types;
    ServerSide server(types, {.maxObjects = 2}); // 객체 하나
    ClientSide clients[] = {ClientSide(types), ClientSide(types)};
    const uint32 connections[] = {Connect(server), Connect(server)};
    auto root = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    for (usize index = 0; index < 2; ++index) {
        CHECK(Deliver(server, clients[index], connections[index]) == 1);
    }

    server.replication.Unregister(id);
    CHECK(Deliver(server, clients[0], connections[0]) == 1);
    auto next = server.Make<ReplicatedInventory>();
    auto full = server.replication.Register({.root = next.Handle()}, server.context);
    CHECK(!full && full.Error() == ErrorCode::CapacityExceeded);
    CHECK(!server.replication.Capture().Find(next.Handle()).IsValid());
    CHECK(Deliver(server, clients[1], connections[1]) == 1);

    // 같은 자리에 다른 세대다.
    const NetObjectId reused = Register(server, {.root = next.Handle()});
    CHECK(reused.Index() == id.Index() && reused.Generation() == id.Generation() + 1);
    CHECK(!server.replication.IsRegistered(id));
    server.Pass();
    CHECK(Deliver(server, clients[0], connections[0]) == 1);
    CHECK(clients[0].replication.Find(id).IsNull());
    CHECK(clients[0].Get<ReplicatedInventory>(reused) != nullptr);

    // 떠난 연결은 기다리지 않는다.
    server.replication.Unregister(reused);
    CHECK(server.replication.AwaitingReuse() == 1);
    server.replication.RemoveConnection(connections[0]);
    CHECK(server.replication.AwaitingReuse() == 0); // 연결 1에는 보낸 적이 없다
}

TEST(NetReplication_OwnersSeeTheirFields) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide clients[] = {ClientSide(types), ClientSide(types)};
    const uint32 connections[] = {Connect(server), Connect(server)};
    auto root = server.Make<ReplicatedModel>();
    ReplicatedModel& model = server.Get(root);
    model.ammo = 30; // OwnerOnly
    model.team = 2;  // InitialOnly
    model.health = 80;
    model.alertness = 0.5f; // 그룹
    const NetObjectId id = Register(server, {.root = root.Handle(), .owner = connections[0]});
    server.Pass();
    for (usize index = 0; index < 2; ++index) {
        CHECK(Deliver(server, clients[index], connections[index]) == 1);
        const ReplicatedModel* copy = clients[index].Get<ReplicatedModel>(id);
        REQUIRE(copy != nullptr);
        CHECK(copy->health == 80 && copy->team == 2 && copy->alertness == 0.0f);
        CHECK(copy->ammo == (index == 0 ? 30 : 0));
    }

    // 처음 뒤에는 InitialOnly가 가지 않고, 남의 필드만 바뀌면 보낼 것이 없다.
    model.team = 3;
    model.ammo = 31;
    server.Mark(root.Handle(), "team");
    server.Mark(root.Handle(), "ammo");
    server.Pass();
    CHECK(Deliver(server, clients[0], connections[0]) == 1);
    CHECK(Deliver(server, clients[1], connections[1]) == 0);
    CHECK(clients[0].Get<ReplicatedModel>(id)->ammo == 31);
    CHECK(clients[0].Get<ReplicatedModel>(id)->team == 2);

    // 소유가 바뀌면 새 소유자가 모두 받는다.
    TestPacket stale;
    model.health = 70;
    server.Mark(root.Handle(), "health");
    server.Pass();
    WritePacket(server, connections[1], stale);
    CHECK(ReadPacket(clients[1], stale.Body()) == ErrorCode::None);
    REQUIRE(server.replication.SetOwner(id, connections[1]));
    Resolve(server, connections[1], stale, true); // 소유자가 되기 전의 것이다
    CHECK(Deliver(server, clients[1], connections[1]) == 1);
    CHECK(clients[1].Get<ReplicatedModel>(id)->ammo == 31);
    CHECK(HasConverged(server, clients[1], connections[1], One(id)));
    CHECK(Deliver(server, clients[0], connections[0]) == 1);
    CHECK(HasConverged(server, clients[0], connections[0], One(id)));
}

TEST(NetReplication_OwnerOnlyObjectsFollowTheOwner) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide clients[] = {ClientSide(types), ClientSide(types)};
    const uint32 connections[] = {Connect(server), Connect(server)};
    auto root = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(
        server,
        {.root = root.Handle(), .filter = NetObjectFilter::OwnerOnly, .owner = connections[0]});
    server.Pass();
    CHECK(Deliver(server, clients[0], connections[0]) == 1);
    CHECK(Deliver(server, clients[1], connections[1]) == 0);
    REQUIRE(server.replication.SetOwner(id, connections[1]));
    CHECK(Deliver(server, clients[0], connections[0]) == 1);
    CHECK(Deliver(server, clients[1], connections[1]) == 1);
    CHECK(clients[0].replication.ObjectCount() == 0);
    CHECK(clients[0].host.lastReason == NetDestroyReason::OutOfScope);
    CHECK(clients[1].Get<ReplicatedWriter>(id) != nullptr);
    CHECK(!server.replication.SetOwner(id, 9));

    // 파괴가 확인되기 전에 돌아온다. 파괴가 사라졌든 도착했든 하나가 남는다.
    for (const bool arrived : {false, true}) {
        REQUIRE(server.replication.SetOwner(id, 0));
        TestPacket destroy;
        WritePacket(server, connections[1], destroy);
        REQUIRE(destroy.bytes != 0);
        REQUIRE(server.replication.SetOwner(id, connections[1]));
        if (arrived) {
            CHECK(ReadPacket(clients[1], destroy.Body()) == ErrorCode::None);
        }

        CHECK(Deliver(server, clients[1], connections[1]) == 1);
        Resolve(server, connections[1], destroy, arrived);
        CHECK(server.replication.RecordState(connections[1], id) == NetRecordState::Present);
        CHECK(clients[1].replication.ObjectCount() == 1);
        CHECK(server.replication.IsSettled(connections[1]));
    }
}

TEST(NetReplication_OldFatesNeverCount) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedModel>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    // 회차 수가 짝수이면 소유자가 아닐 때와 소유자일 때의 결말이 같은 번호로 만난다.

    // 결말을 모르는 채 소유가 계속 바뀐다. 회차가 한 바퀴 돌기 전에 멈춘다.
    constexpr uint32 Turns = 40;
    static TestPacket packets[Turns];
    uint32 sent = 0;
    for (uint32 turn = 0; turn < Turns; ++turn) {
        REQUIRE(server.replication.SetOwner(id, turn % 2 == 0 ? connection : 0));
        WritePacket(server, connection, packets[sent]);
        sent += packets[sent].bytes != 0 ? 1 : 0;
    }

    CHECK(sent > 1 && sent <= 16);
    REQUIRE(server.replication.SetOwner(id, connection));
    server.Get(root).ammo = 77;
    server.Mark(root.Handle(), "ammo");
    server.Pass();
    for (uint32 index = 0; index < sent; ++index) {
        Resolve(server, connection, packets[index], true);
    }

    CHECK(!server.replication.IsSettled(connection));
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.Get<ReplicatedModel>(id)->ammo == 77);
    CHECK(server.replication.IsSettled(connection));
    CHECK(HasConverged(server, client, connection, One(id)));
}

TEST(NetReplication_RecordsBreakAtEveryPacketSize) {
    ReplicationTypes types;
    for (usize capacity = TestLeadingBytes + 24; capacity < TestLeadingBytes + 220; ++capacity) {
        ServerSide server(types, {.recordGuards = capacity % 2 == 0});
        ClientSide client(types, {.recordGuards = capacity % 2 == 0});
        const uint32 connection = Connect(server);
        constexpr usize Count = 12;
        RootRef<ReplicatedWriter> roots[Count];
        NetObjectId ids[Count];
        for (usize index = 0; index < Count; ++index) {
            roots[index] = server.Make<ReplicatedWriter>();
            REQUIRE(server.Get(roots[index]).SetSpeed(static_cast<int32>(index)));
            ids[index] = Register(
                server, {.root = roots[index].Handle(),
                         .required = index == Count - 1 ? NetRequired::All : NetRequired::None});
        }

        server.Pass();
        TestPacket first;
        WritePacket(server, connection, first, capacity);
        if (first.bytes == 0) {
            // 생성 하나도 들어가지 않는다. 더 빈 패킷을 기다린다.
            CHECK(capacity < TestLeadingBytes + 80 && first.more);
            CHECK(server.stats.Total(StatReplOversize) == 0);
            CHECK(Deliver(server, client, connection, NetMaxBodyBytes) == 1);
            CHECK(HasConverged(server, client, connection, ids));
            continue;
        }

        CHECK((first.items[0].id & NetObjectId::MaxIndex) == ids[Count - 1].Index());
        CHECK(ReadPacket(client, first.Body()) == ErrorCode::None);
        Resolve(server, connection, first, true);
        (void)Deliver(server, client, connection, capacity);
        CHECK(HasConverged(server, client, connection, ids));
        CHECK(client.replication.ObjectCount() == Count);
    }
}

TEST(NetReplication_LedgerSpaceLimitsTheRecords) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    RootRef<ReplicatedWriter> roots[5];
    for (RootRef<ReplicatedWriter>& root : roots) {
        root = server.Make<ReplicatedWriter>();
        (void)Register(server, {.root = root.Handle()});
    }

    server.Pass();
    TestPacket packet;
    WritePacket(server, connection, packet, 1100, 2);
    CHECK(packet.itemCount == 2 && !packet.more);
    CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
    WritePacket(server, connection, packet, 1100, 0);
    CHECK(packet.bytes == 0 && !packet.more);
    CHECK(Deliver(server, client, connection, 1100) == 1);
    CHECK(client.replication.ObjectCount() == 5);
}

TEST(NetReplication_ManyRecordsUseMorePackets) {
    // 항목이 byte보다 먼저 차도 다음 패킷으로 이어진다.
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    constexpr usize Count = 600;
    Array<RootRef<ReplicatedWriter>> roots(types.allocator);
    Array<NetObjectId> ids(types.allocator);
    for (usize index = 0; index < Count; ++index) {
        REQUIRE(roots.TryPushBack(server.Make<ReplicatedWriter>()));
        REQUIRE(ids.TryPushBack(Register(server, {.root = roots[index].Handle()})));
    }

    server.Pass();
    (void)Deliver(server, client, connection, NetMaxBodyBytes);
    CHECK(client.replication.ObjectCount() == Count);
    CHECK(HasConverged(server, client, connection, ids.View()));
    for (const NetObjectId id : ids) {
        server.replication.Unregister(id);
    }

    static TestPacket packet;
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    CHECK(packet.itemCount == NetMaxPacketItems && packet.more);
    CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
    Resolve(server, connection, packet, true);
    CHECK(Deliver(server, client, connection, NetMaxBodyBytes) == 2);
    CHECK(client.replication.ObjectCount() == 0 && server.replication.AwaitingReuse() == 0);
}

TEST(NetReplication_NoObjectStarves) {
    ReplicationTypes types;
    for (const NetRequired required : {NetRequired::None, NetRequired::All}) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        constexpr usize Count = 7;
        RootRef<ReplicatedWriter> roots[Count];
        NetObjectId ids[Count];
        for (usize index = 0; index < Count; ++index) {
            roots[index] = server.Make<ReplicatedWriter>();
            ids[index] = Register(server, {.root = roots[index].Handle(), .required = required});
        }

        server.Pass();
        (void)Deliver(server, client, connection);
        // 언제나 모두 바뀌고 한 패스에 둘만 나간다.
        constexpr int32 Passes = 30;
        for (int32 pass = 1; pass <= Passes; ++pass) {
            for (const RootRef<ReplicatedWriter>& root : roots) {
                REQUIRE(server.Get(root).SetSpeed(pass));
            }

            server.Pass();
            TestPacket packet;
            WritePacket(server, connection, packet, TestPacketBytes, 2);
            CHECK(packet.itemCount == 2);
            CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
            Resolve(server, connection, packet, true);
        }

        for (const NetObjectId id : ids) {
            CHECK(client.Get<ReplicatedWriter>(id)->speed > Passes - 4);
        }
    }
}

TEST(NetReplication_HugeObjectsDoNotStopTheOthers) {
    ReplicationTypes types;
    for (const NetRequired required : {NetRequired::None, NetRequired::All}) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto huge = server.Make<ReplicatedInventory>();
        auto small = server.Make<ReplicatedWriter>();
        for (int32 value = 0; value < 400; ++value) {
            REQUIRE(server.Get(huge).order.TryPushBack(value));
        }

        const NetObjectId ids[] = {Register(server, {.root = huge.Handle(), .required = required}),
                                   Register(server, {.root = small.Handle()})};
        server.Pass();

        // 메시지가 앞을 채운 패킷일 수 있다. 큰 것은 다음 패킷에서 다시 보고, 작은 것은 바로 간다.
        TestPacket packet;
        WritePacket(server, connection, packet, NetMaxBodyBytes / 2);
        CHECK(packet.itemCount == 1 && packet.more);
        CHECK(server.stats.Total(StatReplOversize) == 0);
        CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
        Resolve(server, connection, packet, true);

        // 어느 패킷에도 들어가지 않는 것은 메시지로 간다.
        WritePacket(server, connection, packet, NetMaxBodyBytes);
        CHECK(packet.bytes == 0 && !packet.more);
        CHECK(client.Get<ReplicatedWriter>(ids[1]) != nullptr);
        CHECK(client.replication.Find(ids[0]).IsNull() &&
              !server.replication.IsSettled(connection));
        TestMessages messages(types.allocator);
        CHECK(server.replication.SendLargeRecords(connection, messages, server.context) == 1);
        CHECK(server.replication.SendLargeRecords(connection, messages, server.context) == 0);
        CHECK(server.stats.Total(StatReplLargeRecords) == 1);

        // 확인될 때까지 이 객체의 다른 레코드는 나가지 않는다.
        REQUIRE(server.Get(huge).order.TryPushBack(77));
        server.Pass();
        WritePacket(server, connection, packet, NetMaxBodyBytes);
        CHECK(packet.bytes == 0 && messages.Count() == 1);
        CHECK(server.replication.SendLargeRecords(connection, messages, server.context) == 0);
        CHECK(messages.DeliverNext(server, client, connection));
        CHECK(client.Get<ReplicatedInventory>(ids[0])->order.Size() == 400);
        CHECK(Deliver(server, client, connection, NetMaxBodyBytes) == 1);
        CHECK(server.replication.IsSettled(connection));
        CHECK(server.stats.Total(StatReplLargeRecords) == 1);
        CHECK(HasConverged(server, client, connection, ids));
    }
}

TEST(NetReplication_LargeRecordsFollowTheObject) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedInventory>();
    const NetObjectId id = Register(server, {.root = root.Handle(), .owner = connection});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);

    // 갱신도 크면 메시지로 간다.
    const auto grow = [&](int32 count) noexcept {
        for (int32 value = 0; value < count; ++value) {
            REQUIRE(server.Get(root).order.TryPushBack(value));
        }
    };
    grow(500);
    server.Pass();
    TestPacket packet;
    TestMessages messages(types.allocator);
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    CHECK(packet.bytes == 0);
    CHECK(server.replication.SendLargeRecords(connection, messages, server.context) == 1);

    // 모르는 순번은 다른 계층의 것이다.
    server.replication.OnMessageDelivered(connection, messages.FrontSequence() - 1);
    server.replication.OnMessageDelivered(99, messages.FrontSequence());

    // 메시지가 가는 동안 소유가 바뀌고 파괴된다. 파괴는 메시지가 처리된 뒤에 나간다.
    REQUIRE(server.replication.SetOwner(id, 0));
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    CHECK(packet.bytes == 0);
    server.replication.Unregister(id);
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    CHECK(packet.bytes == 0 && server.replication.AwaitingReuse() == 1);
    CHECK(messages.DeliverNext(server, client, connection));
    CHECK(client.Get<ReplicatedInventory>(id)->order.Size() == 500);
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.replication.ObjectCount() == 0 && server.replication.AwaitingReuse() == 0);
    CHECK(server.replication.IsSettled(connection));
}

TEST(NetReplication_LargeRecordsWaitForTheirTurn) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    // 하나가 20 KB쯤이고 길에는 256 KiB까지만 둔다.
    constexpr usize Count = 16;
    RootRef<ReplicatedInventory> roots[Count];
    NetObjectId ids[Count];
    for (usize index = 0; index < Count; ++index) {
        roots[index] = server.Make<ReplicatedInventory>();
        ids[index] = Register(server, {.root = roots[index].Handle()});
    }

    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(server.replication.IsSettled(connection));
    for (const RootRef<ReplicatedInventory>& root : roots) {
        for (int32 key = 0; key < 1000; ++key) {
            String label(types.allocator);
            REQUIRE(label.TryAssign("0123456789abcdef"));
            REQUIRE(server.Get(root).labels.InsertOrAssign(key * 100'000, Move(label)));
        }
    }

    server.Pass();
    TestPacket packet;
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    TestMessages messages(types.allocator);

    // 길이 받지 않으면 다음에 다시 보낸다.
    messages.failure = ErrorCode::OutOfMemory;
    CHECK(server.replication.SendLargeRecords(connection, messages, server.context) == 0);
    messages.failure = ErrorCode::None;
    const usize sent = server.replication.SendLargeRecords(connection, messages, server.context);
    CHECK(sent > 1 && sent < Count && messages.Count() == sent);
    CHECK(messages.Front().Size() * sent <= NetMaxReliableMessageBytes);
    CHECK(messages.Front().Size() * (sent + 1) > NetMaxReliableMessageBytes);
    CHECK(server.replication.SendLargeRecords(connection, messages, server.context) == 0);
    CHECK(messages.DeliverNext(server, client, connection));
    CHECK(server.replication.SendLargeRecords(connection, messages, server.context) == 1);
    (void)Deliver(server, client, connection, NetMaxBodyBytes);
    while (messages.DeliverNext(server, client, connection)) {
    }

    (void)Deliver(server, client, connection, NetMaxBodyBytes);
    CHECK(server.replication.IsSettled(connection));
    CHECK(HasConverged(server, client, connection, ids));

    // 메시지로도 보낼 수 없으면 한 번 알리고 다음 변경에 다시 해 본다.
    server.Get(roots[0]).labels.Clear();
    server.Pass();
    (void)Deliver(server, client, connection, NetMaxBodyBytes);
    for (int32 value = 0; value < 900; ++value) {
        REQUIRE(server.Get(roots[0]).order.TryPushBack(value));
    }

    server.Pass();
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    messages.failure = ErrorCode::InvalidArgument;
    CHECK(server.replication.SendLargeRecords(connection, messages, server.context) == 0);
    CHECK(server.replication.SendLargeRecords(connection, messages, server.context) == 0);
    CHECK(server.stats.Total(StatReplOversize) == 1);
    CHECK(!server.replication.IsSettled(connection));
    messages.failure = ErrorCode::None;
    server.Get(roots[0]).order.Clear();
    server.Pass();
    (void)Deliver(server, client, connection, NetMaxBodyBytes);
    CHECK(server.replication.IsSettled(connection));
    CHECK(HasConverged(server, client, connection, ids));
}

TEST(NetReplication_LargeRecordsCarryGuards) {
    ReplicationTypes types;
    ServerSide server(types, {.recordGuards = true, .checksumInterval = 1});
    ClientSide client(types, {.recordGuards = true, .checksum = true});
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedInventory>();
    for (int32 key = 0; key < 1000; ++key) {
        String label(types.allocator);
        REQUIRE(label.TryAssign("0123456789abcdef"));
        REQUIRE(server.Get(root).labels.InsertOrAssign(key * 100'000, Move(label)));
    }

    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    TestPacket packet;
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    TestMessages messages(types.allocator);
    CHECK(server.replication.SendLargeRecords(connection, messages, server.context) == 1);
    CHECK(messages.Front().Size() > 8192); // 길이가 16 bit를 넘는다
    CHECK(messages.DeliverNext(server, client, connection));
    CHECK(client.stats.Total(StatReplChecksumMismatch) == 0);
    CHECK(HasConverged(server, client, connection, Span<const NetObjectId>(&id, 1)));
}

TEST(NetReplication_LargeRecordsAreReadAgain) {
    ReplicationTypes types;
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ServerSide server(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedInventory>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    for (int32 value = 0; value < 400; ++value) {
        REQUIRE(server.Get(root).order.TryPushBack(value));
    }

    server.Pass();
    TestPacket packet;
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    TestMessages messages(types.allocator);
    REQUIRE(server.replication.SendLargeRecords(connection, messages, server.context) == 1);
    ScopedNetAllocatorOverride scope(failing);
    ClientSide client(types);

    // 다른 월드의 메시지는 건너뛰고, 종류나 끝이 틀리면 위반이다.
    ClientSide elsewhere(types, {.worldEpoch = 2});
    CHECK(elsewhere.replication.ReadMessage(messages.Front(), elsewhere.context));
    CHECK(elsewhere.replication.ObjectCount() == 0);
    CHECK(elsewhere.stats.Total(StatReplEpochSkipped) == 1);
    const Span<const uint8> whole = messages.Front();
    for (const Span<const uint8> wrong :
         {Span<const uint8>(whole.Data(), whole.Size() - 1),
          Span<const uint8>(whole.Data() + 1, whole.Size() - 1), Span<const uint8>()}) {
        ClientSide other(types);
        CHECK(!other.replication.ReadMessage(wrong, other.context));
        // 그 뒤로는 맞는 것도 읽지 않는다. 비우면 처음부터다.
        CHECK(!other.replication.ReadMessage(whole, other.context));
        CHECK(other.replication.ApplyPending(other.context, 0) == 0);
        CHECK(other.host.spawned == 0);
        other.replication.Clear(other.context);
        CHECK((other.replication.ObjectCount() == 0 && other.host.destroyed == 0));
        CHECK(other.replication.ReadMessage(whole, other.context));
        CHECK(other.host.spawned == 1);
        other.replication.Clear(other.context);
    }

    uint32 failures = 0;
    bool done = false;
    for (uint32 attempt = 1; attempt < 200 && !done; ++attempt) {
        failing.FailOnAttempt(attempt);
        done = messages.DeliverNext(server, client, connection);
        failing.DisableFailure();
        CHECK((done || messages.error == ErrorCode::OutOfMemory));
        failures += done ? 0 : 1;
    }

    CHECK(done && failures > 0);
    (void)client.replication.ApplyPending(client.context, 0);
    CHECK(server.replication.IsSettled(connection));
    CHECK(HasConverged(server, client, connection, One(id)));
    client.replication.Clear(client.context);
}

TEST(NetReplication_ReusedConnectionNumbersStartOver) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide first(types);
    ClientSide second(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    auto gone = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle(), .owner = connection});
    const NetObjectId goneId = Register(server, {.root = gone.Handle()});
    server.Pass();
    CHECK(Deliver(server, first, connection) == 1);
    REQUIRE(server.Get(root).SetSpeed(4));
    server.replication.Unregister(goneId);
    server.Pass();
    TestPacket packet;
    WritePacket(server, connection, packet); // 결말을 듣지 못한다
    REQUIRE(packet.itemCount == 2);
    CHECK(server.replication.AwaitingReuse() == 1);
    server.replication.RemoveConnection(connection);
    CHECK(server.replication.AwaitingReuse() == 0 && server.replication.OwnerOf(id) == 0);
    CHECK(server.replication.IsSettled(connection)); // 없는 연결

    CHECK(Connect(server) == connection);
    CHECK(server.replication.RecordState(connection, id) == NetRecordState::Creating);
    CHECK(Deliver(server, second, connection) == 1);
    CHECK(second.Get<ReplicatedWriter>(id)->speed == 4 && !second.host.lastOwned);
    CHECK(server.replication.IsSettled(connection));
    CHECK(HasConverged(server, second, connection, One(id)));
}

TEST(NetReplication_ReplacedTypesAreSentAgain) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriterChild>();
    REQUIRE(server.Get(root).SetSpeed(12));
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    REQUIRE(types.types.RegisterRevision(types.childToken,
                                         GeneratedType<ReplicatedWriterChild>::Schema(),
                                         GeneratedType<ReplicatedWriterChild>::Ops()));
    auto next = types.types.Acquire(TypeIdOf<ReplicatedWriterChild>());
    REQUIRE(next);
    REQUIRE(server.registry.ReplaceRevision(server.access, root.Handle(), next.Value()));

    // 새 상태가 담기기 전에는 보낼 것이 없다.
    TestPacket packet;
    WritePacket(server, connection, packet);
    CHECK(packet.bytes == 0);
    REQUIRE(server.Get(root).SetSpeed(13));
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.Get<ReplicatedWriterChild>(id)->speed == 13);
    CHECK(client.host.spawned == 1 && HasConverged(server, client, connection, One(id)));
}

TEST(NetReplication_FailedRegistrationsDoNotBreakSending) {
    // 자리 64개와 256개의 경계에서 등록이 실패한 뒤에도 보낸다.
    ReplicationTypes types;
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    for (const usize count : {usize{63}, usize{255}}) {
        ScopedNetAllocatorOverride scope(failing);
        ServerSide server(types);
        const uint32 connections[] = {Connect(server), Connect(server)};
        Array<RootRef<ReplicatedWriter>> roots(types.allocator);
        for (usize index = 0; index < count; ++index) {
            REQUIRE(roots.TryPushBack(server.Make<ReplicatedWriter>()));
            (void)Register(server, {.root = roots[index].Handle()});
        }

        auto last = server.Make<ReplicatedWriter>();
        bool added = false;
        uint32 failures = 0;
        for (uint32 attempt = 1; attempt < 100 && !added; ++attempt) {
            failing.FailOnAttempt(attempt);
            added = !!server.replication.Register({.root = last.Handle()}, server.context);
            failing.DisableFailure();
            failures += added ? 0 : 1;
            server.Pass();
            static TestPacket packet;
            for (const uint32 connection : connections) {
                WritePacket(server, connection, packet, NetMaxBodyBytes);
                Resolve(server, connection, packet, false);
            }

            const uint32 extra = Connect(server);
            WritePacket(server, extra, packet, NetMaxBodyBytes);
            CHECK(packet.bytes != 0);
            server.replication.RemoveConnection(extra);
        }

        CHECK(added && failures > 0 && server.replication.ObjectCount() == count + 1);
    }
}

TEST(NetReplication_RegisterFailuresLeaveNothing) {
    ReplicationTypes types;
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    {
        ScopedNetAllocatorOverride scope(failing);
        ServerSide server(types);
        const uint32 connection = Connect(server);
        CHECK(connection == 1);
        auto root = server.Make<ReplicatedWriter>();
        auto part = server.Make<ReplicatedWriter>();
        const NetBasePart subobjects[] = {{.object = part.Handle()}};
        NetObjectId id;
        uint32 failures = 0;
        for (uint32 attempt = 1; attempt < 100 && id.IsNull(); ++attempt) {
            failing.FailOnAttempt(attempt);
            auto added = server.replication.Register(
                {.root = root.Handle(), .subobjects = subobjects}, server.context);
            failing.DisableFailure();
            if (added) {
                id = added.Value();
                continue;
            }

            ++failures;
            CHECK(added.Error() == ErrorCode::OutOfMemory);
            CHECK(server.replication.Store().Count() == 0 && server.replication.ObjectCount() == 0);
            CHECK(server.replication.Find(part.Handle()).IsNull());
        }

        CHECK(!id.IsNull() && failures > 0);
        auto owner =
            server.replication.Register({.root = root.Handle(), .owner = 7}, server.context);
        CHECK(!owner && owner.Error() == ErrorCode::InvalidArgument);
        NetServerReplication idle(server.registry, server.access, types.schemas, types.table);
        auto early = idle.AddConnection(0);
        CHECK(!early && early.Error() == ErrorCode::InvalidArgument);
    }
}

TEST(NetReplication_FailedReadsRecover) {
    ReplicationTypes types;
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    {
        ServerSide server(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedInventory>();
        auto other = server.Make<ReplicatedWriter>();
        NetObjectId ids[] = {Register(server, {.root = root.Handle()}),
                             Register(server, {.root = other.Handle()})};
        for (int32 value = 0; value < 6; ++value) {
            REQUIRE(server.Get(root).order.TryPushBack(value));
            REQUIRE(server.Get(other).AddMark(value));
        }

        REQUIRE(server.Get(root).labels.InsertOrAssign(1, String(types.allocator)));
        server.Pass();
        ScopedNetAllocatorOverride scope(failing);
        ClientSide client(types);
        bool done = false;
        uint32 failures = 0;
        for (uint32 attempt = 1; attempt < 200 && !done; ++attempt) {
            TestPacket packet;
            WritePacket(server, connection, packet, 1100);
            REQUIRE(packet.bytes != 0);
            failing.FailOnAttempt(attempt);
            const ErrorCode error = ReadPacket(client, packet.Body());
            failing.DisableFailure();
            CHECK(error == ErrorCode::None || error == ErrorCode::OutOfMemory);
            done = error == ErrorCode::None;
            failures += done ? 0 : 1;
            Resolve(server, connection, packet, done);
        }

        CHECK(done && failures > 0);
        CHECK(client.replication.ApplyPending(client.context, 0) == 0);
        CHECK(HasConverged(server, client, connection, ids));
        client.replication.Clear(client.context);
        CHECK(client.replication.ObjectCount() == 0 && client.replication.Store().Count() == 0);
        CHECK(client.host.spawned == client.host.destroyed);
    }
}

TEST(NetReplication_ValuesWaitForMemory) {
    ReplicationTypes types;
    rocks::test::NFailAllocator objects(types.allocator);
    ServerSide server(types);
    ClientSide client(types, {}, &objects);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    const ReplicatedWriter* copy = client.Get<ReplicatedWriter>(id);
    REQUIRE(copy != nullptr);
    for (int32 mark = 0; mark < 20; ++mark) {
        REQUIRE(server.Get(root).AddMark(mark));
    }

    // 받은 값은 상태에 있으므로 다시 받지 않아도 된다.
    REQUIRE(server.Get(root).SetSpeed(8));
    server.Pass();
    objects.FailFromAttempt(1);
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(copy->marks.IsEmpty() && copy->speed == 8);
    CHECK(client.replication.ApplyPending(client.context, 0) == 1);
    CHECK(client.stats.Total(StatReplApplyRetry) == 2);
    objects.DisableFailure();
    CHECK(client.replication.ApplyPending(client.context, 0) == 0);
    CHECK(copy->marks.Size() == 20 && HasConverged(server, client, connection, One(id)));

    // 만들 메모리가 없으면 다음에 만들고, 처음 상태를 다 쓰기 전에는 시작하지 않는다.
    uint32 late = 0;
    uint32 unmade = 0;
    for (uint32 attempt = 1; attempt < 60; ++attempt) {
        auto next = server.Make<ReplicatedWriter>();
        for (int32 mark = 0; mark < 20; ++mark) {
            REQUIRE(server.Get(next).AddMark(mark));
        }

        const NetObjectId nextId = Register(server, {.root = next.Handle()});
        server.Pass();
        const uint32 finished = client.host.finished;
        objects.FailOnAttempt(attempt);
        CHECK(Deliver(server, client, connection) == 1);
        objects.DisableFailure();
        unmade += client.replication.Find(nextId).IsNull() ? 1 : 0;
        late += client.host.finished == finished ? 1 : 0;
        CHECK(client.replication.ApplyPending(client.context, 0) == 0);
        CHECK(client.host.finished == finished + 1);
        const ReplicatedWriter* made = client.Get<ReplicatedWriter>(nextId);
        CHECK(made != nullptr && made->marks.Size() == 20);

        server.replication.Unregister(nextId);
        CHECK(Deliver(server, client, connection) == 1);
    }

    CHECK(unmade != 0 && late > unmade);
}

TEST(NetReplication_ObjectsThatCannotBeMadeAreReadAndDropped) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    auto other = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    client.host.spawnError = ErrorCode::NotFound;
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.replication.Find(id).IsNull() && client.host.finished == 0);
    client.host.spawnError = ErrorCode::None;
    REQUIRE(server.Get(root).SetSpeed(1));
    const NetObjectId otherId = Register(server, {.root = other.Handle()});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.Get<ReplicatedWriter>(id) == nullptr);
    CHECK(client.Get<ReplicatedWriter>(otherId) != nullptr);

    // 게임이 먼저 없앤 객체의 레코드도 읽고 넘어간다.
    client.host.Lose(client.replication.Find(otherId));
    REQUIRE(server.Get(other).SetSpeed(2));
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.replication.ApplyPending(client.context, 0) == 0);
    server.replication.Unregister(id);
    server.replication.Unregister(otherId);
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.replication.ObjectCount() == 0 && client.host.destroyed == 1);
}

// 두 쪽의 콘텐츠가 달라 만들지 못한 것은 비울 때까지 남는다. 다른 까닭은 그렇지 않다.
TEST(NetReplication_TypeMismatchesAreRemembered) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto missing = server.Make<ReplicatedWriter>();
    auto different = server.Make<ReplicatedWriter>();
    auto fine = server.Make<ReplicatedWriter>();
    (void)Register(server, {.root = missing.Handle()});
    server.Pass();
    client.host.spawnError = ErrorCode::NotFound;
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(!client.replication.HasTypeMismatch());
    const NetObjectId id = Register(server, {.root = different.Handle()});
    server.Pass();
    client.host.spawnError = ErrorCode::TypeMismatch;
    CHECK(Deliver(server, client, connection) == 1);
    CHECK((client.replication.HasTypeMismatch() && client.replication.Find(id).IsNull()));

    client.host.spawnError = ErrorCode::None;
    const NetObjectId last = Register(server, {.root = fine.Handle()});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK((client.replication.HasTypeMismatch() && !client.replication.Find(last).IsNull()));
    client.replication.Clear(client.context);
    CHECK(!client.replication.HasTypeMismatch());
}

TEST(NetReplication_ReclaimedObjectsAreDropped) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    NetObjectId old;
    {
        auto root = server.Make<ReplicatedWriter>();
        old = Register(server, {.root = root.Handle()});
        server.Pass();
        CHECK(Deliver(server, client, connection) == 1);
        server.Mark(root.Handle(), "speed");
    }

    // 풀지 않고 회수됐고, 새 객체가 그 Registry 자리를 쓴다.
    REQUIRE(server.registry.Collect(server.access));
    auto next = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = next.Handle()});
    server.Pass();
    CHECK(Deliver(server, client, connection) >= 1);
    CHECK(Deliver(server, client, connection) <= 1);
    CHECK(!server.replication.IsRegistered(old));
    CHECK(server.replication.Find(next.Handle()) == id);
    CHECK(client.replication.ObjectCount() == 1);
    REQUIRE(server.Get(next).SetSpeed(6));
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.Get<ReplicatedWriter>(id)->speed == 6);
    CHECK(server.replication.IsSettled(connection));
}

// 모든 연결이 확정해 다시 쓸 일이 없는 객체도, 그 객체의 일부도 마찬가지다.
TEST(NetReplication_ReclaimedPartsAreDropped) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedReferences>();
    auto lost = server.Make<ReplicatedWriter>();
    auto base = server.Make<ReplicatedWriter>();
    auto added = server.Make<ReplicatedWriter>();
    auto kept = server.Make<ReplicatedWriter>();
    const NetBasePart subobjects[] = {{.object = base.Handle()}};
    const NetObjectId ids[] = {Register(server, {.root = root.Handle(), .subobjects = subobjects})};
    const NetObjectId lostId = Register(server, {.root = lost.Handle()});
    REQUIRE(server.replication.AddSubobject(ids[0], added.Handle(), server.context));
    REQUIRE(server.replication.AddSubobject(ids[0], kept.Handle(), server.context));
    for (const ObjectHandle object : {lost.Handle(), base.Handle(), added.Handle()}) {
        REQUIRE(server.Get(root).members.TryPushBack(WeakObjectRef<Object>(object)));
    }

    server.Mark(root.Handle(), "members");
    server.Pass();
    (void)Deliver(server, client, connection);
    REQUIRE(
        (server.replication.IsSettled(connection) && client.replication.PartCount(ids[0]) == 4));
    for (const auto& member : client.Get<ReplicatedReferences>(ids[0])->members) {
        CHECK(!member.Handle().IsNull());
    }

    lost.Reset();
    base.Reset();
    added.Reset();
    REQUIRE(server.registry.Collect(server.access));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(!server.replication.IsRegistered(lostId));
    CHECK((client.replication.ObjectCount() == 1 && client.host.destroyed == 1));
    CHECK(client.host.subobjectsDestroyed == 2);
    CHECK((client.replication.PartCount(ids[0]) == 3 &&
           client.Get<ReplicatedWriter>(ids[0], 1) == nullptr &&
           client.Get<ReplicatedWriter>(ids[0], 2) != nullptr));
    for (const auto& member : client.Get<ReplicatedReferences>(ids[0])->members) {
        CHECK(member.Handle().IsNull());
    }

    CHECK(HasConverged(server, client, connection, ids));
}

// 회수된 부분의 Registry 자리를 같은 객체의 새 부분이 바로 다시 써도 새것은 남는다.
TEST(NetReplication_NewPartsMayReuseTheSlotOfReclaimedOnes) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedReferences>();
    const NetObjectId ids[] = {Register(server, {.root = root.Handle()})};
    auto old = server.Make<ReplicatedWriter>();
    const ObjectHandle lost = old.Handle();
    REQUIRE(server.replication.AddSubobject(ids[0], lost, server.context));
    server.Pass();
    (void)Deliver(server, client, connection);
    REQUIRE(client.replication.PartCount(ids[0]) == 2);

    old.Reset();
    REQUIRE(server.registry.Collect(server.access));
    auto next = server.Make<ReplicatedWriter>();
    REQUIRE((next.Handle().slot == lost.slot && !(next.Handle() == lost)));
    REQUIRE(server.replication.AddSubobject(ids[0], next.Handle(), server.context));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(server.replication.Find(next.Handle()) == ids[0]);

    // 그 뒤의 변경과 참조도 간다.
    REQUIRE(server.Get(next).SetSpeed(7));
    server.Get(root).target = WeakObjectRef<Object>(next.Handle());
    server.Mark(root.Handle(), "target");
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(!client.Get<ReplicatedReferences>(ids[0])->target.Handle().IsNull());
    CHECK(HasConverged(server, client, connection, ids));
    CHECK(client.replication.PartCount(ids[0]) == 2);
    CHECK(server.replication.RemoveSubobject(next.Handle()));
}

// 대기열에 자리가 없으면 연결을 닫게 하지 않고 기다린다. 기다리는 동안 다시 만들지도 않는다.
TEST(NetReplication_LargeRecordsWaitForRoom) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    RootRef<ReplicatedInventory> roots[2];
    NetObjectId ids[2];
    for (usize index = 0; index < 2; ++index) {
        roots[index] = server.Make<ReplicatedInventory>();
        for (int32 value = 0; value < 400; ++value) {
            REQUIRE(server.Get(roots[index]).order.TryPushBack(value));
        }

        ids[index] = Register(server, {.root = roots[index].Handle()});
    }

    server.Pass();
    TestPacket packet;
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    TestMessages messages(types.allocator);
    const auto send = [&]() noexcept {
        return server.replication.SendLargeRecords(connection, messages, server.context);
    };

    // 닫는 중인 연결이다.
    messages.room = NetMessageRoom{};
    CHECK((send() == 0 && messages.asked == 1));
    CHECK(server.stats.Total(StatReplLargeWaiting) == 0);
    messages.room = {.now = 1000, .largest = NetMaxReliableMessageBytes};
    CHECK((send() == 0 && messages.asked == 3)); // 만들어 보고 다시 물었다
    for (uint32 again = 0; again < 5; ++again) {
        CHECK(send() == 0);
    }

    CHECK((messages.asked == 8 && messages.attempts == 0));
    CHECK(server.stats.Total(StatReplLargeWaiting) == 6);
    CHECK(server.stats.Total(StatReplOversize) == 0);
    CHECK(!server.replication.IsSettled(connection));

    // 기다리던 객체가 없어져도 다른 것이 막히지 않는다.
    server.replication.Unregister(ids[0]);
    messages.room.now = 30'000;
    CHECK((send() == 1 && messages.attempts == 1));
    CHECK(messages.DeliverNext(server, client, connection));
    (void)Deliver(server, client, connection);
    CHECK(HasConverged(server, client, connection, One(ids[1])));

    // 비어 있어도 들어가지 않는 크기면 기다리지 않는다.
    for (int32 value = 0; value < 400; ++value) {
        REQUIRE(server.Get(roots[1]).order.TryPushBack(-value));
    }

    server.Pass();
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    messages.room = {.now = 1000, .largest = 1000};
    CHECK((send() == 0 && send() == 0 && messages.attempts == 1));
    CHECK(server.stats.Total(StatReplOversize) == 1);
}

// 저장하는 중이거나 Registry가 바쁘면 만들지 못한다. 영영 못 만드는 것이 아니다.
TEST(NetReplication_ObjectsBusyNowAreMadeLater) {
    ReplicationTypes types;
    for (const ErrorCode error : {ErrorCode::Busy, ErrorCode::OutOfMemory}) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedInventory>();
        auto part = server.Make<ReplicatedWriter>();
        const NetObjectId id = Register(server, {.root = root.Handle()});
        client.host.spawnError = error;
        server.Pass();
        CHECK(Deliver(server, client, connection) == 1);
        CHECK(client.replication.Find(id).IsNull());
        CHECK(client.replication.ApplyPending(client.context, 0) == 1);
        client.host.spawnError = ErrorCode::None;
        CHECK(client.replication.ApplyPending(client.context, 0) == 0);
        CHECK(HasConverged(server, client, connection, One(id)));

        REQUIRE(server.replication.AddSubobject(id, part.Handle(), server.context));
        client.host.subobjectError = error;
        server.Pass();
        CHECK(Deliver(server, client, connection) == 1);
        CHECK(client.replication.ApplyPending(client.context, 0) == 1);
        client.host.subobjectError = ErrorCode::None;
        CHECK(client.replication.ApplyPending(client.context, 0) == 0);
        CHECK(HasConverged(server, client, connection, One(id)));
    }
}

TEST(NetReplication_BadFramesAreRejected) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedModel>();
    auto part = server.Make<ReplicatedWriter>();
    auto inventory = server.Make<ReplicatedInventory>();
    const NetBasePart subobjects[] = {{.object = part.Handle()}};
    (void)Register(server, {.root = root.Handle(), .subobjects = subobjects});
    (void)Register(server, {.root = inventory.Handle()});
    REQUIRE(server.Get(inventory).order.TryPushBack(1));
    server.Pass();
    TestPacket create;
    WritePacket(server, connection, create, 1100);
    REQUIRE(create.bytes != 0);

    // 모르는 객체의 갱신이다.
    CHECK(ReadPacket(client, create.Body()) == ErrorCode::None);
    Resolve(server, connection, create, true);
    REQUIRE(server.Get(part).SetSpeed(3));
    server.Pass();
    TestPacket update;
    WritePacket(server, connection, update, 1100);
    REQUIRE(update.bytes != 0);
    ClientSide fresh(types);
    CHECK(ReadPacket(fresh, update.Body()) == ErrorCode::CorruptData);
    CHECK(fresh.replication.ObjectCount() == 0);

    // 다른 월드의 frame은 위반이 아니다.
    ClientSide elsewhere(types, {.worldEpoch = 3});
    CHECK(ReadPacket(elsewhere, update.Body()) == ErrorCode::None);
    CHECK(elsewhere.stats.Total(StatReplEpochSkipped) == 1);

    // 번호의 폭은 바뀌지 않고, 받는 쪽의 상한을 넘는 번호는 받지 않는다.
    ServerSide narrow(types, {.maxObjects = 64});
    const uint32 narrowConnection = Connect(narrow);
    // 앞의 둘은 보이지 않는다. 첫 레코드가 steady가 모르는 번호 3이어야 폭만 틀린 frame이 된다.
    RootRef<ReplicatedWriter> lone[3];
    for (RootRef<ReplicatedWriter>& root : lone) {
        root = narrow.Make<ReplicatedWriter>();
        const bool last = &root == &lone[2];
        (void)Register(narrow,
                       {.root = root.Handle(),
                        .filter = last ? NetObjectFilter::Always : NetObjectFilter::OwnerOnly});
    }

    for (uint32 pass = 0; pass < 3; ++pass) {
        narrow.Pass();
    }

    TestPacket other;
    WritePacket(narrow, narrowConnection, other);
    REQUIRE(other.bytes != 0);
    ClientSide steady(types);
    CHECK(ReadPacket(steady, create.Body()) == ErrorCode::None);
    CHECK(ReadPacket(steady, other.Body()) == ErrorCode::CorruptData);
    steady.replication.Clear(steady.context);
    CHECK(ReadPacket(steady, other.Body()) == ErrorCode::None);
    ClientSide limited(types, {.maxObjects = 2});
    CHECK(ReadPacket(limited, create.Body()) == ErrorCode::CorruptData);
    CHECK(limited.replication.ObjectCount() == 1);

    // 어떤 bit를 바꾸거나 잘라도 죽지 않는다.
    RandomStream random(6101);
    uint32 rejected = 0;
    for (uint32 trial = 0; trial < 4000; ++trial) {
        ClientSide victim(types);
        const TestPacket& source = trial % 3 == 0 ? update : create;
        if (trial % 3 == 0) {
            CHECK(ReadPacket(victim, create.Body()) == ErrorCode::None);
        }

        uint8 body[sizeof(source.body)];
        for (usize index = 0; index < source.bytes; ++index) {
            body[index] = source.body[index];
        }

        const uint32 flips = 1 + random.NextUInt32Below(4);
        for (uint32 flip = 0; flip < flips; ++flip) {
            const uint32 bit = TestLeadingBytes * NetBitsPerByte +
                               random.NextUInt32Below(static_cast<uint32>(
                                   (source.bytes - TestLeadingBytes) * NetBitsPerByte));
            body[bit / NetBitsPerByte] ^= static_cast<uint8>(1u << (bit % NetBitsPerByte));
        }

        const usize bytes = random.NextUInt32Below(4) == 0
                                ? random.NextUInt32Below(static_cast<uint32>(source.bytes) + 1)
                                : source.bytes;
        const ErrorCode error = ReadPacket(victim, Span<const uint8>(body, bytes));
        CHECK(error == ErrorCode::None || error == ErrorCode::CorruptData);
        rejected += static_cast<uint32>(victim.stats.Total(StatReplApplyRejected));
        CHECK(victim.replication.ApplyPending(victim.context, 0) ==
              0); // 다시 써도 같은 값은 버린다
        victim.replication.Clear(victim.context);
        CHECK(victim.replication.Store().Count() == 0);
    }

    CHECK(rejected != 0);
}

TEST(NetReplication_RevisionsRunOut) {
    ReplicationTypes types;
    ServerSide server(types, {.lastRevision = NetRevisionPending - 2});
    const NetValueContext& context = server.context;
    CHECK(server.replication.BeginPass(1, context));
    auto ended = server.replication.BeginPass(2, context);
    CHECK(!ended && ended.Error() == ErrorCode::CapacityExceeded);
}

} // namespace net_replication_tests_file
} // namespace rocks::net::test
