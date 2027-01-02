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

// 조종하는 연결에만 처음에만 보낸다. 나머지는 바뀔 때마다 받고, 켜고 끌 때 다시 받지 않는다.
TEST(NetReplication_InitialOnlyFieldsMayFollowTheController) {
    ReplicationTypes types;
    ServerSide server(types, {.checksumInterval = 1});
    ClientSide clients[] = {ClientSide(types, {.checksum = true}),
                            ClientSide(types, {.checksum = true})};
    const uint32 links[] = {Connect(server), Connect(server)};
    Subject subject(server);
    const auto run = [&](int32 speed) noexcept {
        REQUIRE(subject.Get().SetSpeed(speed));
        server.Pass();
        (void)Deliver(server, clients[0], links[0]);
        (void)Deliver(server, clients[1], links[1]);
    };
    const auto speedAt = [&](usize client) noexcept {
        return clients[client].Get<ReplicatedWriter>(subject.id)->speed;
    };
    run(1);
    REQUIRE(server.replication.SetController(subject.id, links[0]));
    REQUIRE(server.replication.SetInitialOnlyFields(subject.root.Handle(), subject.fields,
                                                    NetInitialOnlyFor::Controller));
    // 바꾸는 패스의 값은 간다.
    run(2);
    CHECK((speedAt(0) == 2 && speedAt(1) == 2));
    run(3);
    CHECK((speedAt(0) == 2 && speedAt(1) == 3));

    // 조종이 넘어가면 앞의 연결은 지금 값을 받고 뒤의 연결은 그만 받는다.
    REQUIRE(server.replication.SetController(subject.id, links[1]));
    run(4);
    CHECK((speedAt(0) == 4 && speedAt(1) == 4));
    run(5);
    CHECK((speedAt(0) == 5 && speedAt(1) == 4));

    // 목록을 비우면 조종하는 연결만 다시 받는다.
    REQUIRE(server.replication.SetInitialOnlyFields(subject.root.Handle(), {},
                                                    NetInitialOnlyFor::Controller));
    server.Pass();
    CHECK(server.replication.IsSettled(links[0]));
    CHECK(!server.replication.IsSettled(links[1]));
    (void)Deliver(server, clients[1], links[1]);
    CHECK(speedAt(1) == 5);

    // 모두에게 하던 것을 조종하는 연결로 좁혀도 그때의 값이 모두에게 간다.
    REQUIRE(subject.Close());
    run(6);
    run(7);
    CHECK((speedAt(0) == 6 && speedAt(1) == 6));
    REQUIRE(server.replication.SetInitialOnlyFields(subject.root.Handle(), subject.fields,
                                                    NetInitialOnlyFor::Controller));
    server.Pass();
    (void)Deliver(server, clients[0], links[0]);
    (void)Deliver(server, clients[1], links[1]);
    CHECK((speedAt(0) == 7 && speedAt(1) == 7));
    run(8);
    CHECK((speedAt(0) == 8 && speedAt(1) == 7));
    CHECK(clients[0].stats.Total(StatReplChecksumMismatch) == 0);
    CHECK(clients[1].stats.Total(StatReplChecksumMismatch) == 0);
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

    // 같은 필드를 조종하는 연결로 좁힐 때도 기다린다.
    REQUIRE(server.replication.SetController(subject.id, connection));
    server.Pass();
    (void)Deliver(server, client, connection);
    REQUIRE(server.replication.SetInitialOnlyFields(subject.root.Handle(), subject.fields,
                                                    NetInitialOnlyFor::Controller));
    subject.SetTitle("narrowed");
    failing.FailFromAttempt(1);
    (void)server.replication.BeginPass(++server.tick, server.context);
    failing.DisableFailure();
    (void)Deliver(server, client, connection);
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(copy->title.View() == StringView("narrowed"));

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

// 부탁하면 지금 값이 한 번 더 간다. 새 값을 쓰기 앞에 불러도 뒤에 불러도 같다.
TEST(NetReplication_InitialFieldsAreSentAgainOnRequest) {
    ReplicationTypes types;
    for (const bool before : {true, false}) {
        for (const bool lost : {false, true}) {
            ServerSide server(types);
            ClientSide client(types);
            const uint32 connection = Connect(server);
            Subject subject(server);
            REQUIRE(subject.Close());
            server.Pass();
            (void)Deliver(server, client, connection);
            const ReplicatedWriter* copy = client.Get<ReplicatedWriter>(subject.id);
            REQUIRE(copy != nullptr);

            const auto resend = [&]() noexcept {
                return ErrorOf(server.replication.ResendInitialFields(subject.root.Handle()));
            };
            CHECK((!before || resend() == ErrorCode::None));
            REQUIRE(subject.Get().SetSpeed(2));
            CHECK((before || resend() == ErrorCode::None));
            CHECK(resend() == ErrorCode::None); // 두 번 불러도 한 번이다
            server.Pass();
            TestPacket packet;
            WritePacket(server, connection, packet);
            REQUIRE(packet.itemCount == 1);
            if (!lost) {
                CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
            }

            Resolve(server, connection, packet, !lost);
            CHECK(server.replication.IsSettled(connection) != lost);
            (void)Deliver(server, client, connection);
            CHECK((copy->speed == 2 && server.replication.IsSettled(connection)));
            CHECK((client.host.spawned == 1 && client.host.destroyed == 0));

            // 그 뒤의 변경은 다시 부탁할 때까지 가지 않는다.
            REQUIRE(subject.Get().SetSpeed(3));
            server.Pass();
            (void)Deliver(server, client, connection);
            CHECK(copy->speed == 2);
            CHECK(resend() == ErrorCode::None);
            server.Pass();
            (void)Deliver(server, client, connection);
            CHECK(copy->speed == 3);
        }
    }
}

// 타입이 처음에만 보내는 필드도 간다. SetInitialOnlyFields를 부른 적이 없어도 된다.
TEST(NetReplication_InitialConditionFieldsAreSentAgainToo) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedModel>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    const ReplicatedModel* copy = client.Get<ReplicatedModel>(id);
    REQUIRE(copy != nullptr);
    const auto setTeam = [&](int32 team) noexcept {
        server.Get(root).team = team;
        server.Mark(root.Handle(), "team");
        server.Pass();
        (void)Deliver(server, client, connection);
    };
    setTeam(4);
    CHECK(copy->team == 0);
    REQUIRE(server.replication.ResendInitialFields(root.Handle()));
    setTeam(5);
    CHECK(copy->team == 5);
    setTeam(6);
    CHECK(copy->team == 5);

    // 부탁하고 같은 패스에 끝내도 마지막 값이 간다.
    REQUIRE(server.replication.ResendInitialFields(root.Handle()));
    server.Get(root).team = 7;
    server.Mark(root.Handle(), "team");
    server.replication.StopReplication(id, server.context);
    CHECK(ErrorOf(server.replication.ResendInitialFields(root.Handle())) == ErrorCode::NotFound);
    server.Pass();
    for (uint32 round = 0; round < 3; ++round) {
        (void)Deliver(server, client, connection);
    }

    CHECK((copy->team == 7 && client.host.detached == 1));
    auto stray = server.Make<ReplicatedModel>();
    CHECK(ErrorOf(server.replication.ResendInitialFields(stray.Handle())) == ErrorCode::NotFound);
}

// 범위 밖인 연결은 돌아올 때 받는다. 새 값을 담을 메모리가 없으면 담을 때까지 미룬다.
TEST(NetReplication_ResendsWaitForTheValueAndTheScope) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide clients[] = {ClientSide(types), ClientSide(types)};
    const uint32 connections[] = {Connect(server), Connect(server)};
    Subject subject(server, {.keepWhenOutOfScope = true});
    REQUIRE(subject.Close());
    server.Pass();
    const ReplicatedWriter* copies[2] = {};
    for (usize index = 0; index < 2; ++index) {
        (void)Deliver(server, clients[index], connections[index]);
        copies[index] = clients[index].Get<ReplicatedWriter>(subject.id);
        REQUIRE(copies[index] != nullptr);
    }

    auto group = server.replication.AddGroup("Near");
    REQUIRE(group);
    REQUIRE(server.replication.SetGroupMember(group.Value(), connections[0], true));
    REQUIRE(server.replication.SetObjectGroup(subject.id, group.Value()));
    REQUIRE(server.replication.RecordState(connections[1], subject.id) == NetRecordState::Paused);

    // 이미 목록이 있는 객체면 부탁에는 메모리가 들지 않는다.
    subject.SetTitle("attached");
    failing.FailFromAttempt(1);
    CHECK(server.replication.ResendInitialFields(subject.root.Handle()));
    (void)server.replication.BeginPass(++server.tick, server.context);
    failing.DisableFailure();
    (void)Deliver(server, clients[0], connections[0]);
    CHECK(copies[0]->title.IsEmpty());
    server.Pass();
    (void)Deliver(server, clients[0], connections[0]);
    CHECK(copies[0]->title.View() == StringView("attached"));
    CHECK(copies[1]->title.IsEmpty());
    REQUIRE(server.replication.SetGroupMember(group.Value(), connections[1], true));
    (void)Deliver(server, clients[1], connections[1]);
    CHECK(copies[1]->title.View() == StringView("attached"));

    // 목록이 없으면 자리를 잡아야 한다. 잡지 못하면 바뀐 것이 없다.
    auto other = server.Make<ReplicatedModel>();
    (void)Register(server, {.root = other.Handle()});
    failing.FailFromAttempt(1);
    CHECK(ErrorOf(server.replication.ResendInitialFields(other.Handle())) ==
          ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(server.replication.ResendInitialFields(other.Handle()));
    server.Pass();
    for (usize index = 0; index < 2; ++index) {
        (void)Deliver(server, clients[index], connections[index]);
        clients[index].replication.Clear(clients[index].context);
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

// 보일 필드가 하나도 없는 부분도 만들기 레코드에는 빈 mask로 실린다. 빠지면 받는 쪽이 다음 부분의
// 것을 이 부분의 것으로 읽는다.
TEST(NetReplication_CreationsCarryPartsWithNothingVisible) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    Subject subject(server);
    auto hidden = server.Make<ReplicatedWriter>();
    auto last = server.Make<ReplicatedWriter>();
    REQUIRE(server.replication.AddSubobject(subject.id, hidden.Handle(), server.context));
    REQUIRE(server.replication.AddSubobject(subject.id, last.Handle(), server.context));
    for (const StringView field : {"speed", "gold", "rank", "height", "title", "marks", "hit"}) {
        REQUIRE(server.replication.SetFieldReplicated(
            hidden.Handle(), server.FieldId(hidden.Handle(), field), false));
    }

    REQUIRE(subject.Get().SetSpeed(1));
    REQUIRE(server.Get(hidden).SetSpeed(2));
    REQUIRE(server.Get(last).SetSpeed(3));
    REQUIRE(server.Get(last).SetGold(4));
    server.Pass();
    (void)Deliver(server, client, connection);
    REQUIRE((client.Get<ReplicatedWriter>(subject.id, 1) != nullptr &&
             client.Get<ReplicatedWriter>(subject.id, 2) != nullptr));
    CHECK(client.Get<ReplicatedWriter>(subject.id)->speed == 1);
    CHECK(client.Get<ReplicatedWriter>(subject.id, 1)->speed == 0);
    CHECK(client.Get<ReplicatedWriter>(subject.id, 2)->speed == 3);
    CHECK(client.Get<ReplicatedWriter>(subject.id, 2)->gold == 4);

    // 다시 열면 그동안의 값이 간다.
    REQUIRE(server.replication.SetFieldReplicated(hidden.Handle(),
                                                  server.FieldId(hidden.Handle(), "speed"), true));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(client.Get<ReplicatedWriter>(subject.id, 1)->speed == 2);
    CHECK(server.replication.IsSettled(connection));
}

// 생성이 도착했는지 아직 모르는 채 부탁해도 마지막 값이 간다.
TEST(NetReplication_ResendsFollowAnUnansweredCreation) {
    ReplicationTypes types;
    for (const bool firstLost : {false, true}) {
        for (const bool secondLost : {false, true}) {
            ServerSide server(types);
            ClientSide client(types);
            const uint32 connection = Connect(server);
            Subject subject(server);
            REQUIRE(subject.Close());
            server.Pass();
            TestPacket packets[2];
            const bool lost[] = {firstLost, secondLost};
            WritePacket(server, connection, packets[0]);
            REQUIRE(packets[0].itemCount == 1);
            REQUIRE(subject.Get().SetSpeed(4));
            CHECK(server.replication.ResendInitialFields(subject.root.Handle()));
            server.Pass();
            WritePacket(server, connection, packets[1]);
            for (usize index = 0; index < 2; ++index) {
                if (packets[index].bytes != 0 && !lost[index]) {
                    CHECK(ReadPacket(client, packets[index].Body()) == ErrorCode::None);
                }
            }

            for (usize index = 0; index < 2; ++index) {
                if (packets[index].bytes != 0) {
                    Resolve(server, connection, packets[index], !lost[index]);
                }
            }

            (void)Deliver(server, client, connection);
            CHECK(server.replication.IsSettled(connection));
            REQUIRE(client.Get<ReplicatedWriter>(subject.id) != nullptr);
            CHECK(client.Get<ReplicatedWriter>(subject.id)->speed == 4);
            CHECK((client.host.spawned == 1 && client.host.destroyed == 0));
        }
    }
}

// 메시지로 가는 동안 부탁하면 메시지가 처리된 뒤에 한 번 더 간다.
TEST(NetReplication_ResendsWaitForTheMessageInFlight) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedInventory>();
    for (int32 value = 0; value < 900; ++value) {
        REQUIRE(server.Get(root).order.TryPushBack(value));
    }

    const NetObjectId id = Register(server, {.root = root.Handle()});
    const Guid fields[] = {server.FieldId(root.Handle(), "coins")};
    REQUIRE(server.replication.SetInitialOnlyFields(root.Handle(), fields));
    server.Pass();
    TestPacket packet;
    TestMessages messages(types.allocator);
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    REQUIRE(server.replication.SendLargeRecords(connection, messages, server.context) == 1);
    server.Get(root).coins = 31;
    server.Mark(root.Handle(), "coins");
    CHECK(server.replication.ResendInitialFields(root.Handle()));
    server.Pass();
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    CHECK(server.replication.SendLargeRecords(connection, messages, server.context) == 0);
    CHECK(messages.DeliverNext(server, client, connection));
    REQUIRE(client.Get<ReplicatedInventory>(id) != nullptr);
    CHECK(client.Get<ReplicatedInventory>(id)->coins == 0);
    (void)Deliver(server, client, connection, NetMaxBodyBytes);
    CHECK(client.Get<ReplicatedInventory>(id)->coins == 31);
    CHECK((server.replication.IsSettled(connection) && client.host.spawned == 1));
}

// 답이 오지 않는 동안 여러 번 부탁해 회차를 다 써도, 답이 오면 마지막 값이 간다.
TEST(NetReplication_ResendsSurviveRunningOutOfEpochs) {
    ReplicationTypes types;
    constexpr usize Rounds = 40;
    for (const uint32 lossEvery : {1u, 2u, 1000u}) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        Subject subject(server);
        REQUIRE(subject.Close());
        server.Pass();
        (void)Deliver(server, client, connection);
        const ReplicatedWriter* copy = client.Get<ReplicatedWriter>(subject.id);
        REQUIRE(copy != nullptr);
        TestPacket packets[Rounds];
        usize silent = 0;
        for (usize round = 0; round < Rounds; ++round) {
            REQUIRE(subject.Get().SetSpeed(static_cast<int32>(round) + 1));
            CHECK(server.replication.ResendInitialFields(subject.root.Handle()));
            server.Pass();
            WritePacket(server, connection, packets[round]);
            silent += packets[round].bytes == 0 ? 1 : 0;
        }

        CHECK(silent != 0); // 회차를 다 써서 답을 기다렸다
        for (usize round = 0; round < Rounds; ++round) {
            if (packets[round].bytes == 0) {
                continue;
            }

            const bool lost = (round + 1) % lossEvery == 0;
            if (!lost) {
                CHECK(ReadPacket(client, packets[round].Body()) == ErrorCode::None);
            }

            Resolve(server, connection, packets[round], !lost);
        }

        (void)Deliver(server, client, connection);
        CHECK((copy->speed == static_cast<int32>(Rounds) &&
               server.replication.IsSettled(connection)));
        CHECK((client.host.spawned == 1 && client.host.destroyed == 0));
    }
}

// 같은 패스에 소유자가 바뀌면 새 소유자도 새 값으로 받는다.
TEST(NetReplication_ResendsFollowTheOwner) {
    ReplicationTypes types;
    for (const bool keep : {false, true}) {
        ServerSide server(types);
        ClientSide clients[] = {ClientSide(types), ClientSide(types)};
        const uint32 connections[] = {Connect(server), Connect(server)};
        Subject subject(server, {.filter = NetObjectFilter::OwnerOnly,
                                 .keepWhenOutOfScope = keep,
                                 .owner = connections[0]});
        REQUIRE(subject.Close());
        const auto exchange = [&]() noexcept {
            server.Pass();
            for (usize index = 0; index < 2; ++index) {
                (void)Deliver(server, clients[index], connections[index]);
            }
        };
        exchange();
        REQUIRE(clients[0].Get<ReplicatedWriter>(subject.id) != nullptr);
        CHECK(clients[1].replication.ObjectCount() == 0);
        REQUIRE(subject.Get().SetSpeed(6));
        CHECK(server.replication.ResendInitialFields(subject.root.Handle()));
        REQUIRE(server.replication.SetOwner(subject.id, connections[1]));
        exchange();
        REQUIRE(clients[1].Get<ReplicatedWriter>(subject.id) != nullptr);
        CHECK(clients[1].Get<ReplicatedWriter>(subject.id)->speed == 6);
        CHECK(clients[0].replication.ObjectCount() == (keep ? 1u : 0u));
        REQUIRE(server.replication.SetOwner(subject.id, connections[0]));
        exchange();
        REQUIRE(clients[0].Get<ReplicatedWriter>(subject.id) != nullptr);
        CHECK(clients[0].Get<ReplicatedWriter>(subject.id)->speed == 6);
        CHECK((server.replication.IsSettled(connections[0]) &&
               server.replication.IsSettled(connections[1])));
    }
}

// 부분에 건 부탁은 그 부분의 값을 보낸다.
TEST(NetReplication_ResendsWorkForParts) {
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
    CHECK(server.replication.ResendInitialFields(part.Handle()));
    server.Pass();
    (void)Deliver(server, client, connection);
    REQUIRE(client.Get<ReplicatedWriter>(subject.id, 1) != nullptr);
    CHECK(client.Get<ReplicatedWriter>(subject.id, 1)->speed == 4);

    // 부탁한 채 부분을 빼면 부탁도 사라진다.
    CHECK(server.replication.ResendInitialFields(part.Handle()));
    REQUIRE(server.replication.RemoveSubobject(part.Handle()));
    CHECK(ErrorOf(server.replication.ResendInitialFields(part.Handle())) == ErrorCode::NotFound);
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK((server.replication.IsSettled(connection) && client.host.subobjectsDestroyed == 1));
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
