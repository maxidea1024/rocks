#include "NetLevelTestSupport.h"

#include <Base/InitializerList.h>

// 객체마다의 RPC 흐름의 회차가 두 쪽에서 맞는지 본다(Docs/Design/GameNetworking 8.14절).
namespace rocks::net::test {
namespace net_rpc_stream_tests_file {

using namespace reflection_fixture;

struct Pair {
    explicit Pair(ReplicationTypes& types, NetObjectFilter filter = NetObjectFilter::OwnerOnly,
                  bool keep = false, const NetServerReplicationDesc& desc = {}) noexcept
        : server(types, desc), client(types), root(server.Make<ReplicatedWriter>()) {
        auto added = server.replication.AddConnection(0);
        CHECK(added);
        connection = added ? added.Value() : 0;
        auto made = server.replication.Register({.root = root.Handle(),
                                                 .filter = filter,
                                                 .keepWhenOutOfScope = keep,
                                                 .owner = connection},
                                                server.context);
        CHECK(made);
        id = made ? made.Value() : NetObjectId{};
        server.Pass();
    }

    void Own(bool owned) noexcept {
        CHECK(server.replication.SetOwner(id, owned ? connection : 0));
    }

    NetRpcPeer Peer() const noexcept {
        return server.replication.RpcPeerOf(connection, id);
    }

    // 받는 쪽이 아는 회차다. 없으면 -1이다.
    int32 Known() const noexcept {
        const Optional<uint8> stream = client.replication.StreamOf(id);
        return stream ? int32{*stream} : -1;
    }

    bool Agree() const noexcept {
        return Known() == int32{Peer().stream};
    }

    ServerSide server;
    ClientSide client;
    RootRef<ReplicatedWriter> root;
    uint32 connection = 0;
    NetObjectId id{};
};

TEST(NetRpcStream_StartsWithTheObject) {
    ReplicationTypes types;
    Pair pair(types);
    CHECK((pair.Peer().state == NetRecordState::Creating && pair.Peer().owned));
    CHECK((!pair.Peer().roleConfirmed && pair.Known() == -1));
    CHECK(Deliver(pair.server, pair.client, pair.connection) == 1);
    CHECK((pair.Known() == 0 && pair.Agree()));
    CHECK((pair.Peer().state == NetRecordState::Present && pair.Peer().roleConfirmed));

    // 옛 번호와 없는 연결이다.
    const NetObjectId other(pair.id.Index(), static_cast<uint8>(pair.id.Generation() + 1));
    CHECK(pair.server.replication.RpcPeerOf(pair.connection, other).state == NetRecordState::None);
    CHECK(pair.server.replication.RpcPeerOf(9, pair.id).state == NetRecordState::None);
    CHECK((!pair.client.replication.StreamOf(other) &&
           !pair.client.replication.StreamOf(NetObjectId{})));
}

TEST(NetRpcStream_ReenteringStartsANewOne) {
    ReplicationTypes types;
    // 파괴가 사라졌으면 받는 쪽은 있던 객체에 이어 쓰고, 도착했으면 새로 만든다. 어느 쪽이든 앞의
    // 회차와 다르다.
    for (const bool arrived : {false, true}) {
        Pair pair(types);
        CHECK(Deliver(pair.server, pair.client, pair.connection) == 1);
        pair.Own(false);
        TestPacket destroy;
        WritePacket(pair.server, pair.connection, destroy);
        REQUIRE(destroy.bytes != 0);
        pair.Own(true);
        if (arrived) {
            CHECK(ReadPacket(pair.client, destroy.Body()) == ErrorCode::None);
            CHECK(pair.Known() == -1);
        }

        CHECK((pair.Peer().stream == 1 && pair.Peer().state == NetRecordState::Creating));
        CHECK(Deliver(pair.server, pair.client, pair.connection) == 1);
        Resolve(pair.server, pair.connection, destroy, arrived);
        CHECK((pair.Known() == 1 && pair.Agree()));
    }
}

TEST(NetRpcStream_UnsentOnesAreNotUsedUp) {
    ReplicationTypes types;
    Pair pair(types);
    // 한 번도 보내지 않은 만들기다. 드나들기만 해서는 회차를 쓰지 않는다.
    for (uint32 turn = 0; turn < 300; ++turn) {
        pair.Own(false);
        CHECK(pair.Peer().state == NetRecordState::None);
        pair.Own(true);
        CHECK(pair.Peer().stream == 0);
    }

    // 보냈지만 결말을 모르는 만들기는 도착했을 수 있다.
    TestPacket create;
    WritePacket(pair.server, pair.connection, create);
    REQUIRE(create.bytes != 0);
    pair.Own(false);
    pair.Own(true);
    CHECK(pair.Peer().stream == 1);

    // 이번 것은 보내기 전에 다시 나갔다 온다.
    pair.Own(false);
    pair.Own(true);
    CHECK(pair.Peer().stream == 1);
    CHECK(ReadPacket(pair.client, create.Body()) == ErrorCode::None);
    CHECK((pair.Known() == 0 && !pair.Agree()));
    CHECK(Deliver(pair.server, pair.client, pair.connection) == 1);
    Resolve(pair.server, pair.connection, create, true);
    CHECK((pair.Known() == 1 && pair.Agree()));
}

TEST(NetRpcStream_WrapsAround) {
    ReplicationTypes types;
    Pair pair(types);
    for (uint32 turn = 0; turn < 260; ++turn) {
        CHECK(Deliver(pair.server, pair.client, pair.connection) == 1);
        CHECK((pair.Known() == static_cast<int32>(turn % 256) && pair.Agree()));
        pair.Own(false);
        CHECK(Deliver(pair.server, pair.client, pair.connection) == 1);
        CHECK(pair.Known() == -1);
        pair.Own(true);
    }
}

TEST(NetRpcStream_OwnersKeepTheStream) {
    ReplicationTypes types;
    Pair pair(types, NetObjectFilter::Always);
    CHECK(Deliver(pair.server, pair.client, pair.connection) == 1);

    // 처음부터 다시 보내지만 객체는 그대로다. 확정될 때까지는 옛 역할로 보낸 것이 올 수 있다.
    pair.Own(false);
    CHECK((pair.Peer().stream == 0 && !pair.Peer().owned && !pair.Peer().roleConfirmed));
    TestPacket lost;
    WritePacket(pair.server, pair.connection, lost);
    REQUIRE(lost.bytes != 0);
    CHECK(!pair.Peer().roleConfirmed);
    Resolve(pair.server, pair.connection, lost, false);
    CHECK(!pair.Peer().roleConfirmed);
    CHECK(Deliver(pair.server, pair.client, pair.connection) == 1);
    CHECK((pair.Peer().roleConfirmed && !pair.client.replication.IsOwned(pair.id)));
    CHECK((pair.Known() == 0 && pair.Agree()));

    // 역할은 확정될 때까지 레코드마다 실린다.
    pair.Own(true);
    CHECK(Deliver(pair.server, pair.client, pair.connection) == 1);
    CHECK((pair.client.replication.IsOwned(pair.id) && pair.Agree()));
}

TEST(NetRpcStream_PausedObjectsKeepTheStream) {
    ReplicationTypes types;
    Pair pair(types, NetObjectFilter::OwnerOnly, true);
    CHECK(Deliver(pair.server, pair.client, pair.connection) == 1);
    pair.Own(false);
    // 바뀐 역할을 보내지 않으므로 상대는 아직 소유자라고 안다.
    CHECK((pair.Peer().state == NetRecordState::Paused && !pair.Peer().roleConfirmed));
    CHECK(Deliver(pair.server, pair.client, pair.connection) == 0);
    CHECK((pair.client.replication.IsOwned(pair.id) && pair.Known() == 0));
    pair.Own(true);
    CHECK(Deliver(pair.server, pair.client, pair.connection) == 1);
    CHECK((pair.Peer().stream == 0 && pair.Peer().roleConfirmed && pair.Agree()));
}

TEST(NetRpcStream_ReusedNumbersContinue) {
    ReplicationTypes types;
    // 자리가 하나뿐이어야 쓰던 번호를 바로 다시 쓴다.
    Pair pair(types, NetObjectFilter::OwnerOnly, false, {.maxObjects = 2});
    CHECK(Deliver(pair.server, pair.client, pair.connection) == 1);
    pair.server.replication.Unregister(pair.id);
    CHECK(Deliver(pair.server, pair.client, pair.connection) == 1);
    auto next = pair.server.Make<ReplicatedWriter>();
    auto made = pair.server.replication.Register({.root = next.Handle(), .owner = pair.connection},
                                                 pair.server.context);
    REQUIRE(made);
    CHECK(made.Value().Index() == pair.id.Index());
    CHECK(made.Value().Generation() != pair.id.Generation());
    pair.id = made.Value();
    pair.server.Pass();
    CHECK(Deliver(pair.server, pair.client, pair.connection) == 1);
    CHECK((pair.Known() == 1 && pair.Agree()));
}

TEST(NetRpcStream_LargeRecordsCarryIt) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    auto connection = server.replication.AddConnection(0);
    REQUIRE(connection);
    auto root = server.Make<ReplicatedInventory>();
    for (int32 value = 0; value < 400; ++value) {
        REQUIRE(server.Get(root).order.TryPushBack(value));
    }

    auto id = server.replication.Register(
        {.root = root.Handle(), .filter = NetObjectFilter::OwnerOnly, .owner = connection.Value()},
        server.context);
    REQUIRE(id);
    server.Pass();
    for (int32 turn = 0; turn < 3; ++turn) {
        (void)Deliver(server, client, connection.Value(), NetMaxBodyBytes);
        const Optional<uint8> stream = client.replication.StreamOf(id.Value());
        CHECK((stream && *stream == turn));
        CHECK(server.replication.RpcPeerOf(connection.Value(), id.Value()).stream == turn);
        REQUIRE(server.replication.SetOwner(id.Value(), 0));
        (void)Deliver(server, client, connection.Value(), NetMaxBodyBytes);
        CHECK(!client.replication.StreamOf(id.Value()));
        REQUIRE(server.replication.SetOwner(id.Value(), connection.Value()));
    }

    CHECK(server.stats.Total(StatReplLargeRecords) == 3);
}

TEST(NetRpcStream_LevelObjectsLearnItFromTheFirstRecord) {
    ReplicationTypes types;
    LevelRig rig(types);
    rig.Open(1, {.untouched = 0b0001});
    uint32 serial = rig.Load(1);
    rig.Exchange();
    const NetObjectId as = rig.IdOf(1, 0);
    const NetObjectId sent = rig.IdOf(1, 1);
    const auto known = [&rig](NetObjectId id) noexcept {
        const Optional<uint8> stream = rig.client.replication.StreamOf(id);
        return stream ? int32{*stream} : -1;
    };
    // 손대지 않은 객체에는 레코드가 가지 않으므로 회차를 모른다.
    CHECK((rig.RecordOf(as) == NetRecordState::Present && known(as) == -1));
    CHECK(!rig.server.replication.RpcPeerOf(rig.connection, as).roleConfirmed);
    CHECK((known(sent) == 0 && rig.HasConverged()));

    // 소유자가 생기면 역할과 함께 간다.
    REQUIRE(rig.server.replication.SetOwner(as, rig.connection));
    rig.Exchange();
    CHECK((known(as) == 0 && rig.client.replication.IsOwned(as) && rig.HasConverged()));

    // 레벨을 다시 올리면 번호를 새로 잇는다.
    rig.Unload(serial);
    rig.Exchange();
    CHECK(known(as) == -1);
    serial = rig.Load(1);
    rig.Exchange();
    REQUIRE(serial != 0);
    CHECK((known(rig.IdOf(1, 0)) == 1 && known(rig.IdOf(1, 1)) == 1 && rig.HasConverged()));
}

} // namespace net_rpc_stream_tests_file
} // namespace rocks::net::test
