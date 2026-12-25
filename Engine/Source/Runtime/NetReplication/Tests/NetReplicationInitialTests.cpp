#include "NetReplicationTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 실행 중에 "처음에만 보내는 필드"로 바꾸는 것과, 두 객체를 같은 연결이 받는지의
// 시험이다(Docs/Design/GameNetworking 6.28·6.30절).
namespace rocks::net::test {
namespace net_replication_initial_tests_file {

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

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// speed와 title을 처음에만 보낸다. gold는 언제나 간다.
struct Subject {
    explicit Subject(ServerSide& side, const NetObjectDesc& desc = {}) noexcept
        : server(side), root(side.Make<ReplicatedWriter>()) {
        NetObjectDesc own = desc;
        own.root = root.Handle();
        id = Register(side, own);
        fields[0] = side.FieldId(root.Handle(), "speed");
        fields[1] = side.FieldId(root.Handle(), "title");
    }

    ReplicatedWriter& Get() noexcept {
        return server.Get(root);
    }

    Result<void> Close() noexcept {
        return server.replication.SetInitialOnlyFields(root.Handle(), fields);
    }

    Result<void> Open() noexcept {
        return server.replication.SetInitialOnlyFields(root.Handle(), {});
    }

    void SetTitle(StringView title) noexcept {
        REQUIRE(Get().title.TryAssign(title));
        server.Mark(root.Handle(), "title");
    }

    ServerSide& server;
    RootRef<ReplicatedWriter> root;
    NetObjectId id{};
    Guid fields[2];
};

TEST(NetReplication_InitialOnlyFieldsGoWithWholeStates) {
    ReplicationTypes types;
    ServerSide server(types, {.checksumInterval = 1});
    ClientSide clients[] = {ClientSide(types, {.checksum = true}),
                            ClientSide(types, {.checksum = true})};
    const uint32 first = Connect(server);
    Subject subject(server);
    REQUIRE(subject.Get().SetSpeed(1));
    REQUIRE(subject.Close());
    server.Pass();
    (void)Deliver(server, clients[0], first);
    const ReplicatedWriter* copy = clients[0].Get<ReplicatedWriter>(subject.id);
    REQUIRE(copy != nullptr);
    CHECK(copy->speed == 1);

    // 그 뒤의 변경은 가지 않는다. 다른 필드는 간다. 합도 이 필드를 견주지 않는다.
    REQUIRE(subject.Get().SetSpeed(2));
    server.Pass();
    (void)Deliver(server, clients[0], first);
    REQUIRE(subject.Get().SetGold(7));
    server.Pass();
    (void)Deliver(server, clients[0], first);
    CHECK((copy->speed == 1 && copy->gold == 7));
    CHECK(clients[0].stats.Total(StatReplChecksumMismatch) == 0);
    CHECK(server.replication.IsSettled(first));

    // 늦게 들어온 연결은 지금 값으로 만든다. 처음부터 다시 받는 연결도 같다.
    const uint32 second = Connect(server);
    (void)Deliver(server, clients[1], second);
    CHECK(clients[1].Get<ReplicatedWriter>(subject.id)->speed == 2);
    CHECK(copy->speed == 1);
    REQUIRE(server.replication.SetOwner(subject.id, first));
    (void)Deliver(server, clients[0], first);
    CHECK(copy->speed == 2);

    // 처음부터 보내는 레코드를 잃으면 확인될 때까지 이 필드도 다시 간다.
    REQUIRE(subject.Get().SetSpeed(3));
    REQUIRE(server.replication.SetOwner(subject.id, 0));
    server.Pass();
    TestPacket lost;
    WritePacket(server, first, lost);
    REQUIRE(lost.itemCount == 1);
    Resolve(server, first, lost, false);
    (void)Deliver(server, clients[0], first);
    CHECK(copy->speed == 3);

    // 다시 켜면 그 뒤의 변경도 간다.
    REQUIRE(subject.Open());
    REQUIRE(subject.Get().SetSpeed(4));
    server.Pass();
    (void)Deliver(server, clients[0], first);
    CHECK(copy->speed == 4);
    REQUIRE(subject.Get().SetSpeed(5));
    server.Pass();
    (void)Deliver(server, clients[0], first);
    CHECK(copy->speed == 5);

    // 이미 켜진 것을 켜거나 같은 목록을 다시 주면 아무것도 다시 보내지 않는다.
    REQUIRE(subject.Open());
    server.Pass();
    CHECK(server.replication.IsSettled(first));
    REQUIRE(subject.Close());
    server.Pass();
    (void)Deliver(server, clients[0], first);
    REQUIRE(subject.Close());
    server.Pass();
    CHECK(server.replication.IsSettled(first));
    // 바꾸기 전에 되돌린 것도 같다.
    REQUIRE(subject.Open());
    REQUIRE(subject.Close());
    server.Pass();
    CHECK(server.replication.IsSettled(first));

    const Guid unknown[] = {Guid{1, 2}};
    CHECK(ErrorOf(server.replication.SetInitialOnlyFields(subject.root.Handle(), unknown)) ==
          ErrorCode::NotFound);
    auto stray = server.Make<ReplicatedWriter>();
    CHECK(ErrorOf(server.replication.SetInitialOnlyFields(stray.Handle(), {})) ==
          ErrorCode::NotFound);
}

// 바꾸기 바로 앞의 변경과 바꾸는 레코드를 잃어도 그때의 값이 간다. 켤 때도 끌 때도 같다.
TEST(NetReplication_InitialOnlySwitchesDeliverTheirValue) {
    ReplicationTypes types;
    for (const bool closing : {true, false}) {
        for (uint32 losses = 0; losses < 4; ++losses) {
            ServerSide server(types);
            ClientSide client(types);
            const uint32 connection = Connect(server);
            Subject subject(server);
            REQUIRE((closing ? subject.Open() : subject.Close()));
            server.Pass();
            (void)Deliver(server, client, connection);
            const ReplicatedWriter* copy = client.Get<ReplicatedWriter>(subject.id);
            REQUIRE(copy != nullptr);

            TestPacket packets[2];
            REQUIRE(subject.Get().SetSpeed(2));
            server.Pass();
            WritePacket(server, connection, packets[0]);
            REQUIRE((closing ? subject.Close() : subject.Open()));
            REQUIRE(subject.Get().SetSpeed(3));
            server.Pass();
            WritePacket(server, connection, packets[1]);
            REQUIRE(packets[1].itemCount == 1);
            for (uint32 number = 0; number < 2; ++number) {
                const bool delivered = (losses >> number & 1) == 0;
                if (delivered && packets[number].bytes != 0) {
                    CHECK(ReadPacket(client, packets[number].Body()) == ErrorCode::None);
                }

                Resolve(server, connection, packets[number], delivered);
            }

            (void)Deliver(server, client, connection);
            CHECK(copy->speed == 3);
            CHECK(server.replication.IsSettled(connection));
        }
    }
}

// 새 값을 담을 메모리가 없는 패스에는 바뀌지 않는다. 바꾸면 옛 값이 확인된 채 새 값이 가지 못한다.
TEST(NetReplication_InitialOnlySwitchesWaitForTheValue) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types; // 값을 담는 메모리는 schema를 만들 때의 것이다
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    Subject subject(server);
    server.Pass();
    (void)Deliver(server, client, connection);
    const ReplicatedWriter* copy = client.Get<ReplicatedWriter>(subject.id);
    REQUIRE(copy != nullptr);
    REQUIRE(subject.Close());
    subject.SetTitle("resting");
    // 새 목록을 적는 자리는 이미 잡았으므로 문자열만 담지 못한다.
    failing.FailFromAttempt(1);
    (void)server.replication.BeginPass(++server.tick, server.context);
    failing.DisableFailure();
    (void)Deliver(server, client, connection);
    CHECK(copy->title.IsEmpty());
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(copy->title.View() == StringView("resting"));

    // 그 뒤로는 가지 않는다.
    subject.SetTitle("gone");
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(copy->title.View() == StringView("resting"));

    // 자리를 잡지 못하면 바뀌지 않고, 다시 부르면 된다.
    Subject other(server);
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt < 20; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto closed = other.Close();
        failing.DisableFailure();
        if (closed) {
            break;
        }

        CHECK(closed.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures != 0);
    // 되돌리기에는 메모리가 들지 않는다.
    failing.FailFromAttempt(1);
    CHECK(other.Open());
    CHECK(other.Close());
    failing.DisableFailure();
    client.replication.Clear(client.context);
}

// 범위 밖인 동안 바꾼 것도 돌아올 때 그 값이 간다.
TEST(NetReplication_InitialOnlySwitchesReachPausedObjects) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    Subject subject(
        server,
        {.filter = NetObjectFilter::OwnerOnly, .keepWhenOutOfScope = true, .owner = connection});
    server.Pass();
    (void)Deliver(server, client, connection);
    auto group = server.replication.AddGroup("Near");
    REQUIRE(group);
    // 그룹으로 나가야 돌아올 때 소유가 바뀌며 처음부터 보내는 것과 섞이지 않는다.
    REQUIRE(server.replication.SetObjectGroup(subject.id, group.Value()));
    REQUIRE(server.replication.RecordState(connection, subject.id) == NetRecordState::Paused);
    REQUIRE(subject.Close());
    REQUIRE(subject.Get().SetSpeed(8));
    server.Pass();
    CHECK(Deliver(server, client, connection) == 0);
    REQUIRE(server.replication.SetGroupMember(group.Value(), connection, true));
    (void)Deliver(server, client, connection);
    CHECK(client.Get<ReplicatedWriter>(subject.id)->speed == 8);
}

// 끄거나 켜고 같은 tick에 끝내도 마지막 값이 간다. 앞 레코드의 결말이 늦어도 같다.
TEST(NetReplication_InitialOnlySwitchesEndWithTheObject) {
    ReplicationTypes types;
    for (const bool closing : {true, false}) {
        for (const bool delivered : {true, false}) {
            ServerSide server(types);
            ClientSide client(types);
            const uint32 connection = Connect(server);
            Subject subject(server);
            REQUIRE((closing ? subject.Open() : subject.Close()));
            server.Pass();
            (void)Deliver(server, client, connection);
            const ReplicatedWriter* copy = client.Get<ReplicatedWriter>(subject.id);
            REQUIRE(copy != nullptr);
            REQUIRE(subject.Get().SetSpeed(2));
            REQUIRE(subject.Get().SetGold(2));
            server.Pass();
            TestPacket flying;
            WritePacket(server, connection, flying);
            REQUIRE((closing ? subject.Close() : subject.Open()));
            REQUIRE(subject.Get().SetSpeed(3));
            server.replication.StopReplication(subject.id, server.context);
            server.Pass();
            if (delivered) {
                CHECK(ReadPacket(client, flying.Body()) == ErrorCode::None);
            }

            Resolve(server, connection, flying, delivered);
            for (uint32 round = 0; round < 3; ++round) {
                (void)Deliver(server, client, connection);
            }

            CHECK((copy->speed == 3 && copy->gold == 2));
            CHECK((client.host.detached == 1 && server.replication.AwaitingReuse() == 0));
        }
    }
}

// 부분에도 걸 수 있고, 부분을 빼면 설정도 사라진다.
TEST(NetReplication_InitialOnlyFieldsFollowTheirPart) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    Subject subject(server);
    auto part = server.Make<ReplicatedWriter>();
    REQUIRE(server.replication.AddSubobject(subject.id, part.Handle(), server.context));
    REQUIRE(server.replication.SetInitialOnlyFields(part.Handle(), subject.fields));
    server.Pass();
    (void)Deliver(server, client, connection);
    REQUIRE(server.Get(part).SetSpeed(4));
    REQUIRE(subject.Get().SetSpeed(4));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(client.Get<ReplicatedWriter>(subject.id)->speed == 4);
    CHECK(client.Get<ReplicatedWriter>(subject.id, 1)->speed == 0);
    REQUIRE(server.replication.RemoveSubobject(part.Handle()));
    REQUIRE(server.replication.AddSubobject(subject.id, part.Handle(), server.context));
    server.Pass();
    (void)Deliver(server, client, connection);
    REQUIRE(server.Get(part).SetSpeed(5));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(client.Get<ReplicatedWriter>(subject.id, 1)->speed == 5);

    // 바뀌기를 기다리는 채로 풀린 자리를 다른 객체가 써도 섞이지 않는다.
    REQUIRE(subject.Close());
    server.replication.Unregister(subject.id);
    (void)Deliver(server, client, connection);
    Subject next(server);
    server.Pass();
    (void)Deliver(server, client, connection);
    REQUIRE(next.Get().SetSpeed(6));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(client.Get<ReplicatedWriter>(next.id)->speed == 6);
}

TEST(NetReplication_IsSeenWithComparesTheScopes) {
    ReplicationTypes types;
    ServerSide server(types);
    const uint32 one = Connect(server);
    const uint32 two = Connect(server);
    auto red = server.replication.AddGroup("Red");
    auto blue = server.replication.AddGroup("Blue");
    REQUIRE((red && blue));
    constexpr NetObjectFilter Owner = NetObjectFilter::OwnerOnly;
    struct Case {
        NetObjectDesc child;
        NetObjectDesc parent;
        bool seen;
    };
    const Case cases[] = {
        {{}, {}, true},
        {{.owner = one}, {.owner = two}, true},
        {{.filter = Owner, .owner = one}, {}, true},
        {{.keepWhenOutOfScope = true}, {}, true}, // 모두에게 가는 부모는 나가지 않는다
        {{}, {.filter = Owner, .owner = one}, false},
        {{.filter = Owner, .owner = one}, {.filter = Owner, .owner = one}, true},
        {{.filter = Owner, .owner = one}, {.filter = Owner, .owner = two}, false},
        {{.group = red.Value()}, {}, true},
        {{}, {.group = red.Value()}, false},
        {{.group = red.Value()}, {.group = red.Value()}, true},
        {{.group = red.Value()}, {.group = blue.Value()}, false},
        {{.filter = Owner, .owner = one, .group = red.Value()}, {.group = red.Value()}, true},
        {{.filter = Owner, .owner = one},
         {.filter = Owner, .owner = one, .group = red.Value()},
         false},
        {{.filter = Owner, .keepWhenOutOfScope = true, .owner = one},
         {.filter = Owner, .owner = one},
         false},
        {{.filter = Owner, .keepWhenOutOfScope = true, .owner = one},
         {.filter = Owner, .keepWhenOutOfScope = true, .owner = one},
         true},
        {{.filter = Owner, .owner = one},
         {.filter = Owner, .keepWhenOutOfScope = true, .owner = one},
         true},
    };
    for (const Case& entry : cases) {
        Subject child(server, entry.child);
        Subject parent(server, entry.parent);
        CHECK(server.replication.IsSeenWith(child.id, parent.id) == entry.seen);
        // 답이 참이면 지금의 어느 연결에서도 자식만 있지 않다.
        for (const uint32 connection : {one, two}) {
            const bool alone =
                server.replication.RecordState(connection, child.id) != NetRecordState::None &&
                server.replication.RecordState(connection, parent.id) == NetRecordState::None;
            CHECK(!(entry.seen && alone));
        }

        server.replication.Unregister(parent.id);
        CHECK(!server.replication.IsSeenWith(child.id, parent.id));
        CHECK(!server.replication.IsSeenWith(parent.id, child.id));
        server.replication.Unregister(child.id);
    }
}

} // namespace net_replication_initial_tests_file
} // namespace rocks::net::test
