#include "NetReplicationTestSupport.h"

#include <ReflectionTestFixtures/ReplicatedFixture.generated.h>

// 예측하는 클라이언트에 보내는 상태의 시험이다(Docs/Design/GameNetworking 9.22절).
namespace rocks::net::test {
namespace net_controlled_state_tests_file {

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

struct Bed {
    explicit Bed(ReplicationTypes& types) noexcept
        : server(types), client(types), watcher(types), connection(Connect(server)),
          other(Connect(server)), root(server.Make<ReplicatedModel>()),
          id(Register(server, {.root = root.Handle(), .controller = connection})) {
        server.replication.SetControlled(connection, Span<const NetObjectId>(&id, 1));
    }

    void Move(double x) noexcept {
        server.Get(root).velocity = Vec3d(x, 0.0, 0.0);
        server.Mark(root.Handle(), "velocity");
    }

    void Hurt(int32 health) noexcept {
        server.Get(root).health = health;
        server.Mark(root.Handle(), "health");
    }

    // 두 쪽이 같아질 때까지 보낸다.
    void Settle() noexcept {
        server.Pass();
        (void)Deliver(server, client, connection);
        (void)Deliver(server, watcher, other);
    }

    ServerSide server;
    ClientSide client;
    ClientSide watcher;
    uint32 connection;
    uint32 other;
    RootRef<ReplicatedModel> root;
    NetObjectId id;
};

// 예측 필드는 확인될 때까지 레코드마다 가고, 나머지는 바뀐 레코드에만 간다.
TEST(NetControlledState_RepeatsPredictedFieldsUntilConfirmed) {
    ReplicationTypes types;
    Bed bed(types);
    bed.server.Pass();
    TestPacket created;
    CHECK(WriteControlled(bed.server, bed.connection, created)); // 만드는 레코드에 모두 들었다
    REQUIRE(created.itemCount == 1);
    CHECK(ReadPacket(bed.client, created.Body()) == ErrorCode::None);
    bed.server.Pass();
    TestPacket waiting;
    // 받았는지 모르는 동안에는 더 보내지 않고 완전하다고 하지 않는다.
    CHECK((!WriteControlled(bed.server, bed.connection, waiting) && waiting.itemCount == 0));
    Resolve(bed.server, bed.connection, created, true);
    bed.Settle();
    TestPacket still;
    CHECK((WriteControlled(bed.server, bed.connection, still) && still.itemCount == 0));

    bed.Move(1.0);
    bed.Hurt(7);
    bed.server.Pass();
    TestPacket lost;
    CHECK((WriteControlled(bed.server, bed.connection, lost) && lost.itemCount == 1));
    TestPacket same;
    // 같은 패스의 다음 패킷에는 없다. 그 패킷만 받으면 완전하지 않다.
    CHECK((!WriteControlled(bed.server, bed.connection, same) && same.itemCount == 0));
    TestPacket seen;
    WritePacket(bed.server, bed.other, seen);
    CHECK(seen.itemCount == 1);

    // 그 뒤로 바뀌지 않아도 다음 패스에 다시 싣는다.
    bed.server.Pass();
    TestPacket next;
    CHECK((WriteControlled(bed.server, bed.connection, next) && next.itemCount == 1));
    CHECK(next.bytes < lost.bytes);
    CHECK(ReadPacket(bed.client, next.Body()) == ErrorCode::None);
    const ReplicatedModel* here = bed.client.Get<ReplicatedModel>(bed.id);
    CHECK((here->velocity.x == 1.0 && here->health == 100));
    TestPacket watched;
    WritePacket(bed.server, bed.other, watched);
    CHECK(watched.itemCount == 0); // 조종하지 않는 연결에는 한 번이다

    Resolve(bed.server, bed.connection, lost, false);
    Resolve(bed.server, bed.connection, next, true);
    bed.server.Pass();
    TestPacket again;
    CHECK((WriteControlled(bed.server, bed.connection, again) && again.itemCount == 1));
    CHECK(ReadPacket(bed.client, again.Body()) == ErrorCode::None);
    CHECK(here->health == 7);
    Resolve(bed.server, bed.connection, again, true);
    bed.server.Pass();
    TestPacket done;
    CHECK((WriteControlled(bed.server, bed.connection, done) && done.itemCount == 0));

    // 예측하지 않는 필드만 바뀐 것은 한 번 싣고, 닿지 않았어도 완전하다.
    bed.Hurt(8);
    bed.server.Pass();
    TestPacket hurt;
    CHECK((WriteControlled(bed.server, bed.connection, hurt) && hurt.itemCount == 1));
    bed.server.Pass();
    TestPacket quiet;
    CHECK((WriteControlled(bed.server, bed.connection, quiet) && quiet.itemCount == 0));

    // 조종하지 않는 연결의 다음 레코드에는 앞 레코드의 예측 필드가 없다.
    TestPacket later;
    WritePacket(bed.server, bed.other, later);
    REQUIRE(later.itemCount == 1);
    CHECK(ReadPacket(bed.watcher, later.Body()) == ErrorCode::None);
    const ReplicatedModel* there = bed.watcher.Get<ReplicatedModel>(bed.id);
    CHECK((there->velocity.x == 0.0 && there->health == 8));
}

// 보통 경로로 간 레코드도 확인되지 않은 것을 싣고, 이 패킷이 완전한지는 그 패킷만으로 정한다.
TEST(NetControlledState_TellsWhenThePacketIsNotEnough) {
    ReplicationTypes types;
    Bed bed(types);
    bed.Settle();
    bed.Move(2.0);
    bed.server.Pass();
    TestPacket small;
    CHECK(!WriteControlled(bed.server, bed.connection, small, 24)); // 들어가지 않는다
    CHECK(small.itemCount == 0);
    TestPacket rest;
    WritePacket(bed.server, bed.connection, rest);
    CHECK(rest.itemCount == 1);
    bed.Hurt(3);
    bed.server.Pass();
    TestPacket plain;
    WritePacket(bed.server, bed.connection, plain);
    CHECK(ReadPacket(bed.client, plain.Body()) == ErrorCode::None);
    CHECK(bed.client.Get<ReplicatedModel>(bed.id)->velocity.x == 2.0);
    Resolve(bed.server, bed.connection, rest, true);
    Resolve(bed.server, bed.connection, plain, true);
    bed.server.Pass();
    TestPacket packet;
    CHECK(WriteControlled(bed.server, bed.connection, packet));

    // 조종하지 않거나 없어진 객체가 있으면 완전하지 않다. 없으면 견줄 것이 없어 완전하다.
    bed.server.replication.SetControlled(bed.other, Span<const NetObjectId>(&bed.id, 1));
    CHECK(!WriteControlled(bed.server, bed.other, packet));
    bed.server.replication.Unregister(bed.id);
    CHECK(!WriteControlled(bed.server, bed.connection, packet));
    bed.server.replication.SetControlled(bed.connection, {});
    CHECK(WriteControlled(bed.server, bed.connection, packet));
    bed.server.replication.SetControlled(99, {});
}

// 뒤에 쓸 것의 몫은 남긴다. 모자라면 레코드를 싣지 않는다.
TEST(NetControlledState_LeavesRoomForWhatFollows) {
    ReplicationTypes types;
    Bed bed(types);
    bed.Settle();
    usize needed = 0;
    for (usize reserved = TestPacketBytes + 8; needed == 0 && reserved > 0; --reserved) {
        bed.Move(static_cast<double>(reserved));
        bed.server.Pass();
        TestPacket packet;
        const bool isComplete =
            WriteControlled(bed.server, bed.connection, packet, TestPacketBytes, reserved);
        CHECK(isComplete == (packet.itemCount == 1));
        CHECK((packet.itemCount == 0 || packet.bytes + reserved <= TestPacketBytes));
        needed = packet.itemCount == 1 ? packet.bytes : 0;
        Resolve(bed.server, bed.connection, packet, true);
    }

    CHECK(needed != 0);
}

// 더한 부분이 확인되지 않았으면 그것도 되풀이한다.
TEST(NetControlledState_IsNotCompleteWithoutTheNewParts) {
    ReplicationTypes types;
    Bed bed(types);
    bed.Settle();
    auto part = bed.server.Make<ReplicatedModel>();
    REQUIRE(bed.server.replication.AddSubobject(bed.id, part.Handle(), bed.server.context));
    bed.server.Pass();
    TestPacket lost;
    CHECK((WriteControlled(bed.server, bed.connection, lost) && lost.itemCount == 1));
    bed.server.Pass();
    TestPacket next;
    CHECK((WriteControlled(bed.server, bed.connection, next) && next.itemCount == 1));
    CHECK(ReadPacket(bed.client, next.Body()) == ErrorCode::None);
    CHECK(bed.client.replication.StateOf(bed.id, 1).IsValid());
    Resolve(bed.server, bed.connection, lost, false);
    Resolve(bed.server, bed.connection, next, true);
    bed.Settle();

    // 뺀 것에는 바뀐 필드가 없지만 구성이 다르다.
    REQUIRE(bed.server.replication.RemoveSubobject(part.Handle()));
    for (uint32 pass = 0; pass < 2; ++pass) {
        bed.server.Pass();
        TestPacket removed;
        CHECK((WriteControlled(bed.server, bed.connection, removed) && removed.itemCount == 1));
    }
}

} // namespace net_controlled_state_tests_file
} // namespace rocks::net::test
