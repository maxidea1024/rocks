#include "NetReplicationTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/NFailAllocator.h>

// 역할, 그룹, 필드 문, 멈춤, 복제 끝내기, 실행 중의 subobject, 상태 합의
// 시험이다(Docs/Design/GameNetworking 6.6·6.7·6.10·6.14·10.11절).
namespace rocks::net::test {
namespace net_replication_feature_tests_file {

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

NetGroupId Group(ServerSide& server, StringView name) noexcept {
    auto group = server.replication.AddGroup(name);
    CHECK(group);
    return group ? group.Value() : NetGroupId{};
}

Span<const NetObjectId> One(const NetObjectId& id) noexcept {
    return Span<const NetObjectId>(&id, 1);
}

bool Converged(ServerSide& server, ClientSide& client, uint32 connection, NetObjectId id,
               const TestScope& scope = {}) noexcept {
    return HasConverged(server, client, connection, One(id), Span<const TestScope>(&scope, 1));
}

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

TEST(NetReplication_ControllersGetTheirRole) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide clients[] = {ClientSide(types), ClientSide(types)};
    const uint32 connections[] = {Connect(server), Connect(server)};
    auto root = server.Make<ReplicatedModel>();
    server.Get(root).velocity = Vec3d(1.0 / 1024.0, 0.0, 0.0); // 관찰자에게는 0.01 단위다
    const NetObjectId id = Register(server, {.root = root.Handle(), .controller = connections[0]});
    server.Pass();
    for (usize index = 0; index < 2; ++index) {
        CHECK(Deliver(server, clients[index], connections[index]) == 1);
        CHECK(Converged(server, clients[index], connections[index], id));
    }

    CHECK(clients[0].host.lastRole == NetRole::Controlling);
    CHECK(clients[1].host.lastRole == NetRole::Observing);
    CHECK((!clients[0].host.lastOwned && !clients[0].replication.IsOwned(id)));
    CHECK(clients[0].Get<ReplicatedModel>(id)->velocity.x == 1.0 / 1024.0);
    CHECK(clients[1].Get<ReplicatedModel>(id)->velocity.x == 0.0);
    CHECK(clients[0].replication.RoleOf(NetObjectId(9, 0)) == NetRole::None);

    // 값이 바뀌지 않아도 역할은 간다. 새 조종자는 예측 정밀도로 모두 다시 받는다.
    REQUIRE(server.replication.SetController(id, connections[1]));
    CHECK(server.replication.ControllerOf(id) == connections[1]);
    for (usize index = 0; index < 2; ++index) {
        CHECK(Deliver(server, clients[index], connections[index]) == 1);
        CHECK(Converged(server, clients[index], connections[index], id));
        CHECK(clients[index].host.roleChanges == 1);
    }

    CHECK(clients[1].Get<ReplicatedModel>(id)->velocity.x == 1.0 / 1024.0);

    // 역할이 실린 레코드를 잃어도, 확정될 때까지 모든 레코드가 역할을 싣는다.
    REQUIRE(server.replication.SetController(id, 0));
    TestPacket lost;
    WritePacket(server, connections[1], lost);
    REQUIRE(lost.itemCount == 1);
    server.Get(root).health = 9;
    server.Mark(root.Handle(), "health");
    server.Pass();
    TestPacket next;
    WritePacket(server, connections[1], next);
    CHECK(next.bytes < lost.bytes);
    CHECK(ReadPacket(clients[1], next.Body()) == ErrorCode::None);
    CHECK(clients[1].replication.RoleOf(id) == NetRole::Observing);
    CHECK((clients[1].host.roleChanges == 2 && clients[1].Get<ReplicatedModel>(id)->health == 9));
    Resolve(server, connections[1], lost, false);
    Resolve(server, connections[1], next, true);
    CHECK(Deliver(server, clients[1], connections[1]) == 1);
    CHECK(Converged(server, clients[1], connections[1], id));

    CHECK(ErrorOf(server.replication.SetController(id, 9)) == ErrorCode::InvalidArgument);
    REQUIRE(server.replication.SetController(id, connections[0]));
    server.replication.RemoveConnection(connections[0]);
    CHECK(server.replication.ControllerOf(id) == 0);
    server.replication.Unregister(id);
    CHECK(server.replication.ControllerOf(id) == 0);
    CHECK(ErrorOf(server.replication.SetController(id, 0)) == ErrorCode::InvalidArgument);
}

TEST(NetReplication_ObjectGroupsLimitTheScope) {
    ReplicationTypes types;
    ServerSide server(types, {.maxGroups = 2});
    ClientSide client(types);
    const uint32 connection = Connect(server);
    const NetGroupId red = Group(server, "Red");
    const NetGroupId blue = Group(server, "Blue");
    auto full = server.replication.AddGroup("Green");
    CHECK((!full && full.Error() == ErrorCode::CapacityExceeded));
    auto root = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle(), .group = red});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 0);
    CHECK(server.replication.RecordState(connection, id) == NetRecordState::None);

    REQUIRE(server.replication.SetGroupMember(red, connection, true));
    REQUIRE(server.replication.SetGroupMember(red, connection, true));
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(Converged(server, client, connection, id, {.group = red}));
    REQUIRE(server.replication.SetGroupMember(red, connection, false));
    CHECK(Deliver(server, client, connection) == 1);
    CHECK((client.replication.ObjectCount() == 0 &&
           client.host.lastReason == NetDestroyReason::OutOfScope));

    // 그룹을 옮기고 푼다. 쓰는 객체가 남은 그룹은 지울 수 없다.
    CHECK(ErrorOf(server.replication.RemoveGroup(red)) == ErrorCode::Busy);
    REQUIRE(server.replication.SetGroupMember(blue, connection, true));
    REQUIRE(server.replication.SetObjectGroup(id, blue));
    REQUIRE(server.replication.RemoveGroup(red));
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.replication.ObjectCount() == 1);
    REQUIRE(server.replication.SetObjectGroup(id, {}));
    REQUIRE(server.replication.SetGroupMember(blue, connection, false));
    CHECK(Deliver(server, client, connection) == 0);
    CHECK(Converged(server, client, connection, id));
    REQUIRE(server.replication.RemoveGroup(blue));

    // 옛 번호와 없는 연결이다. 새 그룹이 옛 구성원을 물려받지 않는다.
    const NetGroupId next = Group(server, "Next");
    CHECK(!(next == red) && !(next == blue));
    CHECK(!server.replication.Groups().IsMember(next, connection));
    CHECK(ErrorOf(server.replication.SetGroupMember(red, connection, true)) ==
          ErrorCode::InvalidArgument);
    CHECK(ErrorOf(server.replication.SetGroupMember(next, 9, true)) == ErrorCode::InvalidArgument);
    CHECK(ErrorOf(server.replication.SetObjectGroup(id, red)) == ErrorCode::InvalidArgument);
    auto stray = server.Make<ReplicatedWriter>();
    auto rejected =
        server.replication.Register({.root = stray.Handle(), .group = red}, server.context);
    CHECK((!rejected && rejected.Error() == ErrorCode::InvalidArgument));

    // 다음 연결이 같은 번호를 받아도 구성원이 아니다.
    REQUIRE(server.replication.SetGroupMember(next, connection, true));
    server.replication.RemoveConnection(connection);
    CHECK(Connect(server) == connection);
    CHECK(!server.replication.Groups().IsMember(next, connection));

    // 객체가 없어지면 그룹을 놓는다.
    REQUIRE(server.replication.SetObjectGroup(id, next));
    CHECK(ErrorOf(server.replication.RemoveGroup(next)) == ErrorCode::Busy);
    server.replication.Unregister(id);
    CHECK(server.replication.RemoveGroup(next));
}

TEST(NetReplication_FieldGroupsLimitTheFields) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide clients[] = {ClientSide(types), ClientSide(types)};
    const uint32 connections[] = {Connect(server), Connect(server)};
    const NetGroupId red = Group(server, "Red");
    const NetGroupId blue = Group(server, "Blue");
    REQUIRE(server.replication.SetGroupMember(red, connections[0], true));
    REQUIRE(server.replication.SetGroupMember(blue, connections[1], true));
    auto root = server.Make<ReplicatedModel>();
    server.Get(root).alertness = 0.5f;
    const NetObjectId id = Register(server, {.root = root.Handle()});
    const auto send = [&]() noexcept {
        for (usize index = 0; index < 2; ++index) {
            (void)Deliver(server, clients[index], connections[index]);
        }
    };
    const auto seen = [&](usize index) noexcept {
        return clients[index].Get<ReplicatedModel>(id)->alertness;
    };
    server.Pass();
    send();
    CHECK((seen(0) == 0.0f && seen(1) == 0.0f)); // 정하지 않으면 아무에게도 가지 않는다

    // 값이 바뀌지 않아도 새로 보게 된 연결에는 간다.
    REQUIRE(server.replication.SetFieldGroup(id, "Allies", red));
    send();
    CHECK((seen(0) == 0.5f && seen(1) == 0.0f));
    CHECK(Converged(server, clients[0], connections[0], id, {.allies = red}));
    REQUIRE(server.replication.SetFieldGroup(id, "Allies", blue));
    server.Get(root).alertness = 0.75f;
    server.Mark(root.Handle(), "alertness");
    server.Pass();
    send();
    CHECK((seen(0) == 0.5f && seen(1) == 0.75f));
    REQUIRE(server.replication.SetGroupMember(blue, connections[0], true));
    send();
    CHECK(seen(0) == 0.75f);
    CHECK(ErrorOf(server.replication.RemoveGroup(blue)) == ErrorCode::Busy);
    CHECK(server.replication.RemoveGroup(red));
    REQUIRE(server.replication.SetFieldGroup(id, "Allies", {}));
    server.Get(root).alertness = 0.25f;
    server.Mark(root.Handle(), "alertness");
    server.Pass();
    send();
    CHECK((seen(0) == 0.75f && seen(1) == 0.75f));

    CHECK(ErrorOf(server.replication.SetFieldGroup(id, "Enemies", blue)) == ErrorCode::NotFound);
    CHECK(ErrorOf(server.replication.SetFieldGroup(id, "Allies", red)) ==
          ErrorCode::InvalidArgument);

    // 나중에 더한 subobject의 같은 이름에도 적용된다.
    REQUIRE(server.replication.SetFieldGroup(id, "Allies", blue));
    auto writerRoot = server.Make<ReplicatedWriter>();
    auto part = server.Make<ReplicatedModel>();
    server.Get(part).alertness = 0.5f;
    const NetObjectId other = Register(server, {.root = writerRoot.Handle()});
    CHECK(ErrorOf(server.replication.SetFieldGroup(other, "Allies", blue)) == ErrorCode::NotFound);
    REQUIRE(server.replication.AddSubobject(other, part.Handle(), server.context));
    REQUIRE(server.replication.SetFieldGroup(other, "Allies", blue));
    auto late = server.Make<ReplicatedModelChild>();
    server.Get(late).alertness = 0.25f;
    REQUIRE(server.replication.AddSubobject(id, late.Handle(), server.context));
    server.Pass();
    send();
    CHECK(clients[1].Get<ReplicatedModel>(other, 1)->alertness == 0.5f);
    CHECK(clients[1].Get<ReplicatedModel>(id, 1)->alertness == 0.25f);
    CHECK(HasConverged(server, clients[1], connections[1], {{id, other}},
                       {{TestScope{.allies = blue}, TestScope{.allies = blue}}}));
}

TEST(NetReplication_ClosedFieldsWaitUntilTheyOpen) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide clients[] = {ClientSide(types), ClientSide(types)};
    const uint32 connections[] = {Connect(server), Connect(server)};
    auto root = server.Make<ReplicatedInventory>();
    ReplicatedInventory& inventory = server.Get(root);
    for (int32 tag = 0; tag < 40; ++tag) {
        REQUIRE(inventory.tags.Add(tag));
    }

    const NetObjectId id = Register(server, {.root = root.Handle()});
    const Guid tags = server.FieldId(root.Handle(), "tags");
    server.Pass();
    CHECK(Deliver(server, clients[0], connections[0]) == 1);
    REQUIRE(server.replication.SetFieldReplicated(root.Handle(), tags, false));

    // 닫힌 동안의 변경은 가지 않고, 새로 만드는 연결도 처음 값만 본다.
    REQUIRE(inventory.tags.Erase(3));
    REQUIRE(inventory.tags.Add(100));
    inventory.coins = 5;
    server.Mark(root.Handle(), "coins");
    server.Pass();
    CHECK(Deliver(server, clients[0], connections[0]) == 1);
    CHECK(Deliver(server, clients[1], connections[1]) == 1);
    const ReplicatedInventory* first = clients[0].Get<ReplicatedInventory>(id);
    const ReplicatedInventory* second = clients[1].Get<ReplicatedInventory>(id);
    CHECK((first->coins == 5 && first->tags.Contains(3) && !first->tags.Contains(100)));
    CHECK((second->coins == 5 && second->tags.IsEmpty()));
    REQUIRE(inventory.tags.Erase(4));
    server.Pass();
    CHECK(Deliver(server, clients[0], connections[0]) == 0);

    // 켜면 다음 패스에 지금 값이 통째로 간다. 다시 끄면 그 전에 취소된다.
    REQUIRE(server.replication.SetFieldReplicated(root.Handle(), tags, true));
    CHECK(Deliver(server, clients[0], connections[0]) == 0);
    REQUIRE(server.replication.SetFieldReplicated(root.Handle(), tags, false));
    server.Pass();
    CHECK(Deliver(server, clients[0], connections[0]) == 0);
    REQUIRE(server.replication.SetFieldReplicated(root.Handle(), tags, true));
    server.Pass();
    for (usize index = 0; index < 2; ++index) {
        CHECK(Deliver(server, clients[index], connections[index]) == 1);
        CHECK(Converged(server, clients[index], connections[index], id));
    }

    CHECK((!first->tags.Contains(3) && !first->tags.Contains(4) && first->tags.Contains(100)));
    CHECK(second->tags.Count() == 39);

    // 열린 뒤에는 다시 바뀐 원소만 간다.
    REQUIRE(inventory.tags.Add(101));
    server.Pass();
    TestPacket packet;
    WritePacket(server, connections[0], packet);
    CHECK((packet.itemCount == 1 && packet.bytes < TestLeadingBytes + 30));
    CHECK(ReadPacket(clients[0], packet.Body()) == ErrorCode::None);
    Resolve(server, connections[0], packet, true);
    CHECK(Converged(server, clients[0], connections[0], id));

    // 패스 전에 끄고 켠 객체는 처음부터 있던 것과 같다.
    auto fresh = server.Make<ReplicatedInventory>();
    server.Get(fresh).coins = 8;
    const NetObjectId freshId = Register(server, {.root = fresh.Handle()});
    const Guid coins = server.FieldId(fresh.Handle(), "coins");
    REQUIRE(server.replication.SetFieldReplicated(fresh.Handle(), coins, false));
    REQUIRE(server.replication.SetFieldReplicated(fresh.Handle(), coins, true));
    server.Pass();
    CHECK(Deliver(server, clients[0], connections[0]) == 1);
    CHECK(clients[0].Get<ReplicatedInventory>(freshId)->coins == 8);

    CHECK(ErrorOf(server.replication.SetFieldReplicated(root.Handle(), Guid{1, 2}, false)) ==
          ErrorCode::NotFound);
    auto stray = server.Make<ReplicatedInventory>();
    CHECK(ErrorOf(server.replication.SetFieldReplicated(stray.Handle(), tags, false)) ==
          ErrorCode::NotFound);
}

TEST(NetReplication_OpenedFieldsStayWholeWhenKeysAreForgotten) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    auto root = server.Make<ReplicatedInventory>();
    ReplicatedInventory& inventory = server.Get(root);
    for (int32 tag = 0; tag < 4; ++tag) {
        REQUIRE(inventory.tags.Add(tag));
    }

    const NetObjectId id = Register(server, {.root = root.Handle()});
    const Guid tags = server.FieldId(root.Handle(), "tags");
    server.Pass();

    // 꺼 둔 동안 지운 키가 상한(16개)까지 쌓인다.
    REQUIRE(server.replication.SetFieldReplicated(root.Handle(), tags, false));
    for (int32 tag = 100; tag < 116; ++tag) {
        REQUIRE(inventory.tags.Add(tag));
        server.Pass();
        REQUIRE(inventory.tags.Erase(tag));
        server.Pass();
    }

    // 이 연결은 꺼진 필드를 받은 적이 없다.
    const uint32 connection = Connect(server);
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    REQUIRE(server.replication.SetFieldReplicated(root.Handle(), tags, true));
    server.Pass();
    REQUIRE(inventory.tags.Erase(0)); // 지운 키의 기록을 정리하게 한다
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.Get<ReplicatedInventory>(id)->tags.Count() == 3);
    CHECK(Converged(server, client, connection, id));
}

TEST(NetReplication_KeptObjectsPauseOutOfScope) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle(),
                                             .filter = NetObjectFilter::OwnerOnly,
                                             .keepWhenOutOfScope = true,
                                             .owner = connection});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    ReplicatedWriter* copy = client.Get<ReplicatedWriter>(id);
    REQUIRE(copy != nullptr);
    REQUIRE(server.replication.SetOwner(id, 0));
    CHECK(server.replication.RecordState(connection, id) == NetRecordState::Paused);
    REQUIRE(server.Get(root).SetSpeed(5));
    server.Pass();
    CHECK(Deliver(server, client, connection) == 0);
    CHECK((copy->speed == 0 && client.host.destroyed == 0));
    CHECK(server.replication.IsSettled(connection));

    REQUIRE(server.replication.SetOwner(id, connection));
    CHECK(Deliver(server, client, connection) == 1);
    CHECK((client.Get<ReplicatedWriter>(id) == copy && copy->speed == 5));
    CHECK((client.host.spawned == 1 && server.replication.IsSettled(connection)));

    // 그룹으로 나가면 돌아올 때 그사이 바뀐 필드만 간다.
    const NetGroupId group = Group(server, "Near");
    REQUIRE(server.replication.SetObjectGroup(id, group));
    CHECK(server.replication.RecordState(connection, id) == NetRecordState::Paused);
    REQUIRE(server.Get(root).SetGold(6));
    server.Pass();
    REQUIRE(server.replication.SetGroupMember(group, connection, true));
    TestPacket packet;
    WritePacket(server, connection, packet);
    CHECK((packet.itemCount == 1 && packet.bytes < TestLeadingBytes + 24));
    CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
    Resolve(server, connection, packet, true);
    CHECK((copy->gold == 6 && Converged(server, client, connection, id, {.group = group})));

    // 멈춘 채로 없어지면 파괴는 간다.
    REQUIRE(server.replication.SetGroupMember(group, connection, false));
    server.replication.Unregister(id);
    CHECK(Deliver(server, client, connection) == 1);
    CHECK((client.replication.ObjectCount() == 0 && server.replication.AwaitingReuse() == 0));
}

TEST(NetReplication_FilterChangesLimitTheScope) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide owner(types);
    ClientSide other(types);
    const uint32 mine = Connect(server);
    const uint32 theirs = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle(), .owner = mine});
    server.Pass();
    CHECK((Deliver(server, owner, mine) == 1 && Deliver(server, other, theirs) == 1));

    // 소유자만 남는다. 같은 값은 아무것도 보내지 않는다.
    REQUIRE(server.replication.SetFilter(id, NetObjectFilter::OwnerOnly, false));
    REQUIRE(server.replication.SetFilter(id, NetObjectFilter::OwnerOnly, false));
    CHECK(server.replication.RecordState(theirs, id) == NetRecordState::Destroying);
    CHECK((Deliver(server, owner, mine) == 0 && Deliver(server, other, theirs) == 1));
    CHECK((owner.host.destroyed == 0 && other.host.destroyed == 1));

    // 다시 모두에게 가고, 남기기로 하면 나가도 멈추기만 한다.
    REQUIRE(server.replication.SetFilter(id, NetObjectFilter::Always, true));
    CHECK((Deliver(server, other, theirs) == 1 && other.host.spawned == 2));
    REQUIRE(server.replication.SetFilter(id, NetObjectFilter::OwnerOnly, true));
    CHECK(server.replication.RecordState(theirs, id) == NetRecordState::Paused);
    CHECK((Deliver(server, other, theirs) == 0 && other.host.destroyed == 1));

    // 멈춘 채로 남기기를 끄면 없어진다.
    REQUIRE(server.replication.SetFilter(id, NetObjectFilter::OwnerOnly, false));
    CHECK((Deliver(server, other, theirs) == 1 && other.host.destroyed == 2));
    CHECK((server.replication.IsSettled(mine) && server.replication.IsSettled(theirs)));

    server.replication.Unregister(id);
    CHECK(ErrorOf(server.replication.SetFilter(id, NetObjectFilter::Always, false)) ==
          ErrorCode::InvalidArgument);
}

TEST(NetReplication_StoppedObjectsStayOnClients) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide clients[] = {ClientSide(types), ClientSide(types), ClientSide(types)};
    const uint32 connections[] = {Connect(server), Connect(server), Connect(server)};
    const NetGroupId near = Group(server, "Near");
    const NetGroupId allies = Group(server, "Allies");
    REQUIRE(server.replication.SetGroupMember(near, connections[0], true));
    REQUIRE(server.replication.SetGroupMember(near, connections[1], true));
    REQUIRE(server.replication.SetGroupMember(allies, connections[0], true));
    auto root = server.Make<ReplicatedModel>();
    auto part = server.Make<ReplicatedWriter>();
    const NetBasePart subobjects[] = {{.object = part.Handle()}};
    const NetObjectId id = Register(server, {.root = root.Handle(),
                                             .subobjects = subobjects,
                                             .keepWhenOutOfScope = true,
                                             .group = near});
    REQUIRE(server.replication.SetFieldGroup(id, "Allies", allies));
    server.Pass();
    CHECK(Deliver(server, clients[0], connections[0]) == 1);
    CHECK(Deliver(server, clients[1], connections[1]) == 1);
    REQUIRE(server.replication.SetGroupMember(near, connections[1], false));

    // 마지막 패스 뒤에 바뀐 값까지 가고, 서버 객체는 곧바로 없애도 된다.
    server.Get(root).health = 12;
    server.Get(root).alertness = 0.5f;
    server.Mark(root.Handle(), "health");
    server.Mark(root.Handle(), "alertness");
    REQUIRE(server.Get(part).SetSpeed(8));
    server.replication.StopReplication(id, server.context);
    CHECK((!server.replication.IsRegistered(id) && server.replication.ObjectCount() == 0));
    CHECK(server.replication.Find(root.Handle()).IsNull());
    CHECK(ErrorOf(server.replication.SetOwner(id, 0)) == ErrorCode::InvalidArgument);
    root.Reset();
    part.Reset();
    REQUIRE(server.registry.Collect(server.access));
    server.Pass();
    TestPacket packet;
    WritePacket(server, connections[0], packet);
    REQUIRE(packet.itemCount == 1);
    CHECK(ReadPacket(clients[0], packet.Body()) == ErrorCode::None);
    const ReplicatedModel* copy = clients[0].Get<ReplicatedModel>(id);
    const ReplicatedWriter* copyPart = clients[0].Get<ReplicatedWriter>(id, 1);
    CHECK((copy->health == 12 && copy->alertness == 0.5f && copyPart->speed == 8));
    CHECK(clients[0].host.detached == 0);
    Resolve(server, connections[0], packet, false);          // ACK만 잃었다
    CHECK(Deliver(server, clients[0], connections[0]) == 1); // 마지막 값을 다시 보낸다
    CHECK(Deliver(server, clients[0], connections[0]) == 1);
    CHECK((clients[0].host.detached == 1 && clients[0].host.destroyed == 0));
    CHECK(clients[0].host.lastDetached == copy->Handle());
    CHECK((clients[0].replication.ObjectCount() == 0 && copy->health == 12));

    // 멈춘 연결은 옛 값인 채로 떼어지고, 만든 적 없는 연결에는 아무것도 가지 않는다.
    CHECK(server.replication.AwaitingReuse() == 1);
    CHECK(Deliver(server, clients[1], connections[1]) == 1);
    CHECK((clients[1].host.detached == 1 && clients[1].replication.ObjectCount() == 0));
    CHECK(Deliver(server, clients[2], connections[2]) == 0);
    CHECK(server.replication.AwaitingReuse() == 0);
    CHECK((server.replication.RemoveGroup(near) && server.replication.RemoveGroup(allies)));
    server.replication.StopReplication(id, server.context); // 옛 번호

    // 아무도 모르는 객체는 바로 자리를 놓는다. 자리는 다시 쓴다.
    auto lone = server.Make<ReplicatedWriter>();
    const NetObjectId loneId = Register(server, {.root = lone.Handle()});
    server.replication.StopReplication(loneId, server.context);
    CHECK((server.replication.AwaitingReuse() == 0 && server.replication.Store().Count() == 0));

    // 생성이 가는 중이었으면 마지막 값을 받은 뒤에 뗀다.
    auto late = server.Make<ReplicatedWriter>();
    const NetObjectId lateId = Register(server, {.root = late.Handle()});
    server.Pass();
    WritePacket(server, connections[0], packet);
    REQUIRE(server.Get(late).SetSpeed(4));
    server.replication.StopReplication(lateId, server.context);
    CHECK(ReadPacket(clients[0], packet.Body()) == ErrorCode::None);
    Resolve(server, connections[0], packet, true);
    server.Pass();
    WritePacket(server, connections[0], packet);
    CHECK(ReadPacket(clients[0], packet.Body()) == ErrorCode::None);
    CHECK(clients[0].Get<ReplicatedWriter>(lateId)->speed == 4);
    Resolve(server, connections[0], packet, true);
    CHECK(Deliver(server, clients[0], connections[0]) == 1);
    CHECK(clients[0].host.detached == 2);
    server.replication.RemoveConnection(connections[1]);
    server.replication.RemoveConnection(connections[2]);
    CHECK(server.replication.AwaitingReuse() == 0);
}

TEST(NetReplication_DetachWaitsForTheLastValues) {
    ReplicationTypes types;
    rocks::test::NFailAllocator objects(types.allocator);
    ServerSide server(types);
    ClientSide client(types, {}, &objects);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    auto other = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    const NetObjectId otherId = Register(server, {.root = other.Handle()});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    for (int32 mark = 0; mark < 20; ++mark) {
        REQUIRE(server.Get(root).AddMark(mark));
    }

    server.replication.StopReplication(id, server.context);
    server.Pass();
    objects.FailFromAttempt(1);
    CHECK(Deliver(server, client, connection) == 1); // 마지막 값
    CHECK(Deliver(server, client, connection) == 1); // 그것이 확정된 뒤의 떼어 내기
    // 상태는 이쪽에 있으므로 서버는 자리를 놓아도 된다. 같은 frame의 다른 객체도 막히지 않는다.
    CHECK((client.host.detached == 0 && server.replication.AwaitingReuse() == 0));
    REQUIRE(server.Get(other).SetSpeed(5));
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.Get<ReplicatedWriter>(otherId)->speed == 5);
    CHECK(client.replication.ApplyPending(client.context, 0) == 1);
    const ReplicatedWriter* copy = client.Get<ReplicatedWriter>(id);
    REQUIRE(copy != nullptr);
    CHECK(copy->marks.IsEmpty());

    objects.DisableFailure();
    CHECK(client.replication.ApplyPending(client.context, 0) == 0);
    CHECK((client.host.detached == 1 && copy->marks.Size() == 20));
    CHECK((client.replication.ObjectCount() == 1 && client.replication.Find(id).IsNull()));
    CHECK(client.stats.Total(StatReplDetached) == 1);
}

// 마지막 값이 확정되기 전에 필드 그룹이 바뀌면 그때의 구성을 따른다.
TEST(NetReplication_LastValuesFollowTheFieldGroups) {
    ReplicationTypes types;
    for (const bool joins : {true, false}) {
        for (const bool sent : {true, false}) {
            ServerSide server(types, {.checksumInterval = 1});
            ClientSide client(types, {.checksum = true});
            const uint32 connection = Connect(server);
            const NetGroupId red = Group(server, "Red");
            REQUIRE(server.replication.SetGroupMember(red, connection, !joins));
            auto root = server.Make<ReplicatedModel>();
            server.Get(root).alertness = 0.5f;
            const NetObjectId id = Register(server, {.root = root.Handle()});
            REQUIRE(server.replication.SetFieldGroup(id, "Allies", red));
            server.Pass();
            CHECK(Deliver(server, client, connection) == 1);
            const ReplicatedModel* copy = client.Get<ReplicatedModel>(id);
            REQUIRE(copy != nullptr);
            CHECK(copy->alertness == (joins ? 0.0f : 0.5f));

            server.Get(root).alertness = 0.75f;
            server.Mark(root.Handle(), "alertness");
            server.replication.StopReplication(id, server.context);
            server.Pass();
            TestPacket late;
            if (sent) {
                WritePacket(server, connection, late, NetMaxBodyBytes);
            }

            REQUIRE(server.replication.SetGroupMember(red, connection, joins));
            if (sent) {
                // 옛 구성으로 쓴 레코드의 확정으로 끝내지 않는다.
                CHECK(ReadPacket(client, late.Body()) == ErrorCode::None);
                Resolve(server, connection, late, true);
            }

            CHECK(Deliver(server, client, connection) == 1);
            CHECK(Deliver(server, client, connection) == 1);
            CHECK((client.host.detached == 1 && server.replication.AwaitingReuse() == 0));
            CHECK(copy->alertness == (joins || sent ? 0.75f : 0.5f));
            CHECK(client.stats.Total(StatReplChecksumMismatch) == 0);
        }
    }
}

// 떼어 내기를 기다리는 동안 서버가 그 번호를 다시 쓰거나 이쪽이 처음으로 돌아가도 객체는 남는다.
TEST(NetReplication_WaitingDetachesEndWhenTheNumberIsNeeded) {
    ReplicationTypes types;
    for (const bool reused : {true, false}) {
        rocks::test::NFailAllocator objects(types.allocator);
        ServerSide server(types, {.maxObjects = 2});
        ClientSide client(types, {.maxObjects = 2}, &objects);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        const NetObjectId id = Register(server, {.root = root.Handle()});
        server.Pass();
        CHECK(Deliver(server, client, connection) == 1);
        const ObjectHandle kept = client.replication.Find(id);
        for (int32 mark = 0; mark < 20; ++mark) {
            REQUIRE(server.Get(root).AddMark(mark));
        }

        server.replication.StopReplication(id, server.context);
        server.Pass();
        objects.FailFromAttempt(1);
        CHECK(Deliver(server, client, connection) == 1); // 마지막 값
        CHECK(Deliver(server, client, connection) == 1); // 떼어 내기
        REQUIRE((client.host.detached == 0 && client.replication.ObjectCount() == 1));
        REQUIRE(server.replication.AwaitingReuse() == 0);
        objects.DisableFailure();
        if (!reused) {
            client.replication.Clear(client.context);
            CHECK((client.host.detached == 1 && client.host.destroyed == 0));
            CHECK(client.replication.ObjectCount() == 0);
            continue;
        }

        auto next = server.Make<ReplicatedWriter>();
        REQUIRE(server.Get(next).SetSpeed(3));
        const NetObjectId nextId = Register(server, {.root = next.Handle()});
        CHECK((nextId.Index() == id.Index() && nextId.Generation() != id.Generation()));
        server.Pass();
        CHECK(Deliver(server, client, connection) == 1);
        CHECK((client.host.detached == 1 && client.host.lastDetached == kept));
        CHECK(client.host.destroyed == 0);
        CHECK(client.stats.Total(StatReplCreateReplaced) == 0);
        const ReplicatedWriter* made = client.Get<ReplicatedWriter>(nextId);
        REQUIRE(made != nullptr);
        CHECK(made->speed == 3);
        CHECK(Converged(server, client, connection, nextId));
    }
}

TEST(NetReplication_ObjectsTooLargeToSendStillEnd) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    const NetGroupId near = Group(server, "Near");
    REQUIRE(server.replication.SetGroupMember(near, connection, true));
    auto root = server.Make<ReplicatedInventory>();
    const NetObjectId id =
        Register(server, {.root = root.Handle(), .keepWhenOutOfScope = true, .group = near});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    TestMessages messages(types.allocator);
    messages.failure = ErrorCode::InvalidArgument; // 메시지로도 보낼 수 없는 크기다
    const auto grow = [&]() noexcept {
        for (int32 value = 0; value < 900; ++value) {
            REQUIRE(server.Get(root).order.TryPushBack(value));
        }

        server.Pass();
        TestPacket packet;
        WritePacket(server, connection, packet, NetMaxBodyBytes);
        CHECK(server.replication.SendLargeRecords(connection, messages, server.context) == 0);
        CHECK(!server.replication.IsSettled(connection));
    };

    // 큰 필드를 끄면 나머지가 가고, 더 기다릴 것이 없다.
    grow();
    const Guid order = server.FieldId(root.Handle(), "order");
    REQUIRE(server.replication.SetFieldReplicated(root.Handle(), order, false));
    (void)Deliver(server, client, connection, NetMaxBodyBytes);
    CHECK(server.replication.IsSettled(connection));
    REQUIRE(server.replication.SetFieldReplicated(root.Handle(), order, true));

    // 범위 밖에서는 기다리게 하지 않는다. 돌아오면 다시 해 본다.
    grow();
    REQUIRE(server.replication.SetGroupMember(near, connection, false));
    CHECK(server.replication.IsSettled(connection));
    REQUIRE(server.replication.SetGroupMember(near, connection, true));
    TestPacket packet;
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    CHECK(server.replication.SendLargeRecords(connection, messages, server.context) == 0);
    CHECK(!server.replication.IsSettled(connection));

    // 마지막 값을 보낼 수 없어도 끝난다.
    const usize before = client.Get<ReplicatedInventory>(id)->order.Size();
    server.replication.StopReplication(id, server.context);
    server.Pass();
    WritePacket(server, connection, packet, NetMaxBodyBytes);
    CHECK(server.replication.SendLargeRecords(connection, messages, server.context) == 0);
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.host.detached == 1 && client.host.destroyed == 0);
    CHECK(server.replication.IsSettled(connection) && server.replication.AwaitingReuse() == 0);
    CHECK(before < 900);
}

TEST(NetReplication_SubobjectsComeAndGo) {
    ReplicationTypes types;
    for (const bool guards : {false, true}) {
        ServerSide server(types, {.recordGuards = guards});
        ClientSide client(types, {.recordGuards = guards});
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedInventory>();
        auto base = server.Make<ReplicatedWriter>();
        auto kept = server.Make<ReplicatedWriter>();
        const NetBasePart subobjects[] = {{.object = base.Handle()}, {.object = kept.Handle()}};
        const NetObjectId id = Register(server, {.root = root.Handle(), .subobjects = subobjects});
        server.Pass();
        CHECK(Deliver(server, client, connection) == 1);

        auto child = server.Make<ReplicatedWriterChild>();
        auto model = server.Make<ReplicatedModel>();
        server.Get(child).AddBonus(3);
        server.Get(model).team = 6; // InitialOnly
        REQUIRE(server.replication.AddSubobject(id, child.Handle(), server.context));
        REQUIRE(server.replication.AddSubobject(id, model.Handle(), server.context));
        CHECK(server.replication.Find(model.Handle()) == id);
        CHECK(ErrorOf(server.replication.AddSubobject(id, model.Handle(), server.context)) ==
              ErrorCode::AlreadyExists);
        server.Pass();

        // 더한 레코드를 잃고 뒤의 레코드가 먼저 닿아도 처음 상태가 온전하다.
        TestPacket lost;
        WritePacket(server, connection, lost, 600);
        REQUIRE(lost.itemCount == 1);
        REQUIRE(server.Get(child).SetSpeed(2));
        server.Pass();
        TestPacket next;
        WritePacket(server, connection, next, 600);
        CHECK(ReadPacket(client, next.Body()) == ErrorCode::None);
        CHECK((client.host.subobjectsMade == 2 && client.host.subobjectsFinished == 2));
        CHECK(client.Get<ReplicatedWriterChild>(id, 3)->bonus == 3);
        CHECK(client.Get<ReplicatedModel>(id, 4)->team == 6);
        Resolve(server, connection, lost, false);
        Resolve(server, connection, next, true);
        (void)Deliver(server, client, connection);
        CHECK(Converged(server, client, connection, id));

        // 더한 것과 등록 때의 것을 뺀다. 남은 것의 자리는 바뀌지 않는다.
        REQUIRE(server.replication.RemoveSubobject(child.Handle()));
        REQUIRE(server.replication.RemoveSubobject(base.Handle()));
        child.Reset();
        base.Reset();
        REQUIRE(server.registry.Collect(server.access));
        CHECK(Deliver(server, client, connection) == 0); // 다음 패스에 간다
        REQUIRE(server.Get(kept).SetSpeed(7));
        server.Pass();
        CHECK(Deliver(server, client, connection) == 1);
        CHECK(client.host.subobjectsDestroyed == 2);
        CHECK((client.replication.PartCount(id) == 4 &&
               client.Get<ReplicatedWriter>(id, 1) == nullptr &&
               client.Get<ReplicatedWriter>(id, 2)->speed == 7));
        CHECK(Converged(server, client, connection, id));

        // 늦게 온 연결은 지금 구성으로 만든다.
        ClientSide late(types, {.recordGuards = guards});
        const uint32 lateConnection = Connect(server);
        CHECK(Deliver(server, late, lateConnection, 600) == 1);
        CHECK((late.host.subobjectsDestroyed == 1 && late.host.subobjectsMade == 1));
        CHECK(Converged(server, late, lateConnection, id));

        CHECK(ErrorOf(server.replication.RemoveSubobject(root.Handle())) == ErrorCode::NotFound);
        CHECK(ErrorOf(server.replication.RemoveSubobject(ObjectHandle{})) == ErrorCode::NotFound);
        server.replication.Unregister(id);
        CHECK(ErrorOf(server.replication.RemoveSubobject(kept.Handle())) == ErrorCode::NotFound);
        CHECK(ErrorOf(server.replication.AddSubobject(id, kept.Handle(), server.context)) ==
              ErrorCode::InvalidArgument);
        CHECK(Deliver(server, client, connection) == 1);
        CHECK((client.replication.Store().Count() == 0));
    }
}

// 등록하기 전에 없어진 기본 부분도 자리는 남긴다. 그래야 뒤의 것이 받는 쪽과 같은 순서다.
TEST(NetReplication_EmptyBasePartsKeepTheOrder) {
    ReplicationTypes types;
    for (const bool guards : {false, true}) {
        ServerSide server(types, {.recordGuards = guards});
        ClientSide client(types, {.recordGuards = guards});
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedInventory>();
        auto kept = server.Make<ReplicatedWriter>();
        REQUIRE(server.Get(kept).SetSpeed(7));
        const NetBasePart subobjects[] = {
            {.type = TypeIdOf<ReplicatedModel>()},
            {.object = kept.Handle(), .type = TypeIdOf<ReplicatedWriter>()},
            {.type = TypeIdOf<ReplicatedWriter>()},
        };
        const NetObjectId id = Register(server, {.root = root.Handle(), .subobjects = subobjects});
        const Span<const NetObjectPart> parts = server.replication.Parts(id);
        REQUIRE(parts.Size() == 4);
        CHECK((parts[1].object.IsNull() && parts[2].object == kept.Handle() &&
               parts[3].object.IsNull() && parts[3].schema == parts[2].schema));
        CHECK(server.replication.FindReference(kept.Handle()).part == 2);
        server.Pass();
        CHECK(Deliver(server, client, connection) == 1);
        // 받는 쪽은 셋을 만들고 둘을 없앴다.
        CHECK(client.host.subobjectsDestroyed == 2 && client.host.subobjectsMade == 0);
        CHECK((client.replication.PartCount(id) == 4 &&
               client.Get<ReplicatedModel>(id, 1) == nullptr &&
               client.Get<ReplicatedWriter>(id, 2)->speed == 7 &&
               client.Get<ReplicatedWriter>(id, 3) == nullptr));
        CHECK(Converged(server, client, connection, id));

        // 없어진 것 대신 만든 것은 더한 것으로 간다.
        auto remade = server.Make<ReplicatedWriter>();
        REQUIRE(server.Get(remade).SetSpeed(9));
        REQUIRE(server.replication.AddSubobject(id, remade.Handle(), server.context));
        server.Pass();
        CHECK(Deliver(server, client, connection) == 1);
        CHECK(client.host.subobjectsMade == 1 && client.Get<ReplicatedWriter>(id, 4)->speed == 9);

        // 마지막 값을 남기고 끝내는 길도 빈 자리를 지난다.
        server.replication.StopReplication(id, server.context);
        CHECK(Deliver(server, client, connection) == 1);
        CHECK(client.host.detached == 1 && client.host.destroyed == 0);
        CHECK(server.replication.IsSettled(connection) && server.replication.AwaitingReuse() == 0);

        // 첫 패스 앞에 끝내도 빈 자리와 상관없이 남긴다. 아직 만들지 않은 연결에는 가지 않는다.
        auto brief = server.Make<ReplicatedInventory>();
        const NetObjectId early = Register(
            server, {.root = brief.Handle(), .subobjects = Span<const NetBasePart>(subobjects, 1)});
        server.replication.StopReplication(early, server.context);
        server.Pass();
        CHECK(Deliver(server, client, connection) == 0);
        CHECK(client.host.spawned == 1 && server.replication.AwaitingReuse() == 0);
    }
}

TEST(NetReplication_WrongBasePartsAreRejected) {
    ReplicationTypes types;
    ServerSide server(types);
    auto root = server.Make<ReplicatedInventory>();
    auto part = server.Make<ReplicatedWriter>();
    const auto refused = [&](const NetBasePart& last) noexcept {
        const NetBasePart subobjects[] = {{.object = part.Handle()}, last};
        auto id = server.replication.Register({.root = root.Handle(), .subobjects = subobjects},
                                              server.context);
        // 앞의 것까지 남김없이 되돌린다.
        CHECK(server.replication.ObjectCount() == 0 && server.replication.Store().Count() == 0);
        CHECK(server.replication.Find(part.Handle()).IsNull());
        return id ? ErrorCode::None : id.Error();
    };
    auto other = server.Make<ReplicatedModel>();
    CHECK(refused({}) == ErrorCode::InvalidArgument);
    CHECK(refused({.type = TypeId{1, 2}}) == ErrorCode::NotFound);
    CHECK(refused({.object = other.Handle(), .type = TypeIdOf<ReplicatedWriter>()}) ==
          ErrorCode::InvalidArgument);
    CHECK(server.replication.Find(other.Handle()).IsNull());
    CHECK(refused({.object = part.Handle()}) == ErrorCode::AlreadyExists);
    const NetBasePart good[] = {{.object = part.Handle()}, {.object = other.Handle()}};
    CHECK(server.replication.Register({.root = root.Handle(), .subobjects = good}, server.context));
}

TEST(NetReplication_SubobjectsThatCannotBeMadeWaitOrDrop) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedInventory>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    auto first = server.Make<ReplicatedWriter>();
    REQUIRE(server.Get(first).SetSpeed(1));
    REQUIRE(server.replication.AddSubobject(id, first.Handle(), server.context));
    server.Get(root).coins = 2;
    server.Mark(root.Handle(), "coins");
    server.Pass();
    client.host.subobjectError = ErrorCode::OutOfMemory;
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.Get<ReplicatedInventory>(id)->coins == 2); // 나머지는 기다리지 않는다
    CHECK((client.host.subobjectsMade == 0 &&
           client.replication.ApplyPending(client.context, 0) == 1));
    client.host.subobjectError = ErrorCode::None;
    CHECK(client.replication.ApplyPending(client.context, 0) == 0);
    CHECK((client.host.subobjectsFinished == 1 && client.Get<ReplicatedWriter>(id, 1)->speed == 1));
    CHECK(Converged(server, client, connection, id));

    // 다른 오류면 그 부분만 버리고, 레코드는 계속 읽는다.
    auto second = server.Make<ReplicatedWriter>();
    REQUIRE(server.replication.AddSubobject(id, second.Handle(), server.context));
    server.Pass();
    client.host.subobjectError = ErrorCode::NotFound;
    CHECK(Deliver(server, client, connection) == 1);
    client.host.subobjectError = ErrorCode::None;
    CHECK(client.replication.ApplyPending(client.context, 0) == 0);
    REQUIRE(server.Get(second).SetSpeed(4));
    REQUIRE(server.Get(first).SetSpeed(5));
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK((client.Get<ReplicatedWriter>(id, 2) == nullptr &&
           client.Get<ReplicatedWriter>(id, 1)->speed == 5));
    REQUIRE(server.replication.RemoveSubobject(second.Handle()));
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK((client.host.subobjectsDestroyed == 0 && Converged(server, client, connection, id)));
}

TEST(NetReplication_SubobjectsStartWithTheirWholeState) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    {
        ReplicationTypes types; // 상태의 블록도 이 allocator에서 나온다
        ServerSide server(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedInventory>();
        const NetObjectId id = Register(server, {.root = root.Handle()});
        server.Pass();
        ClientSide client(types);
        CHECK(Deliver(server, client, connection) == 1);
        auto part = server.Make<ReplicatedWriter>();
        for (int32 value = 0; value < 6; ++value) {
            REQUIRE(server.Get(part).AddMark(value));
        }

        REQUIRE(server.replication.AddSubobject(id, part.Handle(), server.context));
        server.Pass();
        bool done = false;
        uint32 failures = 0;
        for (uint32 attempt = 1; attempt < 60 && !done; ++attempt) {
            TestPacket packet;
            WritePacket(server, connection, packet);
            failing.FailOnAttempt(attempt);
            done = ReadPacket(client, packet.Body()) == ErrorCode::None;
            failing.DisableFailure();
            (void)client.replication.ApplyPending(client.context, 0);
            Resolve(server, connection, packet, done);
            failures += done ? 0 : 1;
            // 처음 상태를 다 받기 전에는 만들지 않는다.
            CHECK((client.host.subobjectsFinished == 1) == done);
        }

        CHECK(done && failures > 1);
        CHECK(Converged(server, client, connection, id));
        client.replication.Clear(client.context);
    }
}

TEST(NetReplication_EndedObjectsLetTheirGroupsGo) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    const NetGroupId red = Group(server, "Red");
    REQUIRE(server.replication.SetGroupMember(red, connection, true));
    auto root = server.Make<ReplicatedModel>();
    const NetObjectId id = Register(server, {.root = root.Handle(), .group = red});
    REQUIRE(server.replication.SetFieldGroup(id, "Allies", red));
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);

    // 연결이 파괴를 확인하기 전에도 그룹은 풀린다.
    server.replication.Unregister(id);
    CHECK(server.replication.AwaitingReuse() == 1);
    CHECK(server.replication.RemoveGroup(red));
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.host.destroyed == 1 && server.replication.AwaitingReuse() == 0);
}

TEST(NetReplication_FirstValuesReplaceTheDefaults) {
    // 받는 쪽 객체의 기본값(100)은 상태의 처음 값과 다르다.
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedModel>();
    server.Get(root).health = 0;
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    REQUIRE(client.Get<ReplicatedModel>(id) != nullptr);
    CHECK(client.Get<ReplicatedModel>(id)->health == 0);
}

TEST(NetReplication_RemovedSubobjectsForgetTheirGroups) {
    ReplicationTypes types;
    ServerSide server(types);
    const NetGroupId red = Group(server, "Red");
    auto root = server.Make<ReplicatedInventory>();
    auto base = server.Make<ReplicatedModel>();
    auto added = server.Make<ReplicatedModel>();
    const NetBasePart subobjects[] = {{.object = base.Handle()}};
    const NetObjectId id = Register(server, {.root = root.Handle(), .subobjects = subobjects});
    REQUIRE(server.replication.SetFieldGroup(id, "Allies", red));
    REQUIRE(server.replication.AddSubobject(id, added.Handle(), server.context));

    // 같은 타입이 남아 있는 동안은 설정도 남는다.
    REQUIRE(server.replication.RemoveSubobject(base.Handle()));
    CHECK(ErrorOf(server.replication.RemoveGroup(red)) == ErrorCode::Busy);
    REQUIRE(server.replication.RemoveSubobject(added.Handle()));
    CHECK(ErrorOf(server.replication.SetFieldGroup(id, "Allies", red)) == ErrorCode::NotFound);
    CHECK(server.replication.RemoveGroup(red));

    // 다시 더한 것은 새로 정한다.
    const NetGroupId blue = Group(server, "Blue");
    REQUIRE(server.replication.AddSubobject(id, base.Handle(), server.context));
    REQUIRE(server.replication.SetFieldGroup(id, "Allies", blue));
    CHECK(ErrorOf(server.replication.RemoveGroup(blue)) == ErrorCode::Busy);
}

TEST(NetReplication_ObjectsHoldALimitedNumberOfParts) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedInventory>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    Array<RootRef<ReplicatedWriter>> parts(types.allocator);
    for (usize index = 0; index < 255; ++index) {
        REQUIRE(parts.TryPushBack(server.Make<ReplicatedWriter>()));
        REQUIRE(server.replication.AddSubobject(id, parts[index].Handle(), server.context));
    }

    auto more = server.Make<ReplicatedWriter>();
    CHECK(ErrorOf(server.replication.AddSubobject(id, more.Handle(), server.context)) ==
          ErrorCode::CapacityExceeded);
    server.Pass();
    (void)Deliver(server, client, connection, NetMaxBodyBytes);
    CHECK((client.host.subobjectsMade == 255 && Converged(server, client, connection, id)));
    REQUIRE(server.replication.RemoveSubobject(parts[9].Handle()));
    REQUIRE(server.replication.AddSubobject(id, more.Handle(), server.context));
    server.Pass();
    (void)Deliver(server, client, connection, NetMaxBodyBytes);
    CHECK((client.host.subobjectsDestroyed == 1 && Converged(server, client, connection, id)));
}

TEST(NetReplication_ChecksumsFindDifferentStates) {
    ReplicationTypes types;
    ServerSide server(types, {.recordGuards = true, .checksumInterval = 1});
    ClientSide client(types, {.recordGuards = true, .checksum = true});
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedInventory>();
    auto part = server.Make<ReplicatedWriter>();
    const NetBasePart subobjects[] = {{.object = part.Handle()}};
    const NetObjectId id = Register(server, {.root = root.Handle(), .subobjects = subobjects});
    REQUIRE(server.Get(root).order.TryPushBack(4));
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK((client.stats.Total(StatReplChecksumMismatch) == 0 &&
           client.replication.TakeMismatch().IsNull()));

    // 받지 못한 변경이 있으면 견주지 않는다.
    REQUIRE(server.Get(part).SetGold(3));
    server.Pass();
    TestPacket lost;
    WritePacket(server, connection, lost);
    server.Get(root).coins = 1;
    server.Mark(root.Handle(), "coins");
    server.Pass();
    TestPacket next;
    WritePacket(server, connection, next);
    CHECK(ReadPacket(client, next.Body()) == ErrorCode::None);
    CHECK(client.stats.Total(StatReplChecksumMismatch) == 0);
    Resolve(server, connection, lost, false);
    Resolve(server, connection, next, true);
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(Converged(server, client, connection, id));

    // 받는 쪽 상태만 바꾼다. 바뀐 필드가 실리지 않아도 알아챈다.
    const NetStateRef ref = client.replication.StateOf(id, 1);
    const NetTypeSchema& type = *client.replication.Store().Type(ref);
    const Span<const uint8> state = client.replication.Store().State(ref);
    const int32 wrong = 77;
    REQUIRE(type.Schema().Quantize(
        0, &wrong, Span<uint8>(const_cast<uint8*>(state.Data()), state.Size()), client.context));
    for (int32 coins = 2; coins < 4; ++coins) {
        server.Get(root).coins = coins;
        server.Mark(root.Handle(), "coins");
        server.Pass();
        CHECK(Deliver(server, client, connection) == 1);
    }

    // 다시 받을 때까지 한 번만 알린다.
    CHECK(client.stats.Total(StatReplChecksumMismatch) == 1);
    CHECK(client.replication.TakeMismatch() == id);
    CHECK(client.replication.TakeMismatch().IsNull());
    server.replication.Resend(connection, id);
    server.replication.Resend(9, id);
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(Converged(server, client, connection, id));
    server.Get(root).coins = 9;
    server.Mark(root.Handle(), "coins");
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    CHECK(client.stats.Total(StatReplChecksumMismatch) == 1);
}

// 전체를 받아도 다르면 다시 청하지 않는다. 읽고 쓰는 방식이 두 쪽에서 다르다는 뜻이라 같은 것이
// 되풀이해 올 뿐이다. 시험은 합을 망가뜨려 그렇게 보이게 한다.
TEST(NetReplication_WholeStatesThatStillDifferAreNotRequestedAgain) {
    ReplicationTypes types;
    // 합이 하나 건너 실리면 전체를 실은 레코드에는 합이 없다. 그 뒤의 갱신에서 알아챈다.
    for (const uint32 interval : {1u, 2u}) {
        String text(types.allocator);
        LogCounter logs(types.allocator, &text);
        ServerSide server(types, {.checksumInterval = interval});
        ClientSide client(types, {.checksum = true});
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedWriter>();
        const NetObjectId id = Register(server, {.root = root.Handle()});
        const auto mismatches = [&client]() noexcept {
            return client.stats.Total(StatReplChecksumMismatch);
        };
        // 합은 레코드의 끝 32 bit이고 본문의 끝까지는 채운 bit뿐이다. 끝에서 셋째 byte는 언제나
        // 합의 것이다.
        const auto deliver = [&](bool spoil) noexcept {
            TestPacket packet;
            WritePacket(server, connection, packet);
            REQUIRE(packet.itemCount == 1);
            packet.body[packet.bytes - 3] ^= spoil ? 0xFF : 0;
            CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
            Resolve(server, connection, packet, true);
        };
        int32 speed = 0;
        // 합이 실린 갱신 하나다.
        const auto change = [&](bool spoil) noexcept {
            for (uint32 sent = 0; sent < interval; ++sent) {
                REQUIRE(server.Get(root).SetSpeed(++speed));
                server.Pass();
                deliver(spoil && sent + 1 == interval);
            }
        };
        const auto describes = [&](StringView part) noexcept {
            StringBuilder<1024> page(types.allocator);
            CHECK(client.replication.DescribeObject(id, {}, page));
            return page.View().Contains(part, StringComparison::CaseSensitive);
        };
        server.Pass();
        deliver(false);
        if (interval == 2) {
            // 다음 것부터 change의 끝에 합이 오게 맞춘다.
            REQUIRE(server.Get(root).SetSpeed(++speed));
            server.Pass();
            deliver(false);
        }

        change(true);
        CHECK((mismatches() == 1 && client.replication.TakeMismatch() == id));
        CHECK(describes("it waits for the whole state"));

        // 청한 전체가 와도 다르다. interval이 2면 전체에는 합이 없고 다음 갱신이 알려 준다.
        server.replication.Resend(connection, id);
        deliver(interval == 1);
        if (interval == 2) {
            REQUIRE(server.Get(root).SetSpeed(++speed));
            server.Pass();
            deliver(true);
        }

        CHECK((mismatches() == 2 && client.replication.TakeMismatch().IsNull()));
        CHECK(describes("even after the whole state arrived"));
        CHECK(text.Contains("even after the whole state arrived", StringComparison::CaseSensitive));
        const uint32 errors = logs.errors;

        // 계속 달라도 다시 청하지도 적지도 않는다. 다른 까닭으로 전체가 또 와도 같다.
        for (uint32 round = 0; round < 3; ++round) {
            change(true);
        }

        server.replication.Resend(connection, id);
        deliver(interval == 1);
        if (interval == 2) {
            REQUIRE(server.Get(root).SetSpeed(++speed));
            server.Pass();
            deliver(true);
        }

        CHECK((mismatches() == 2 && client.replication.TakeMismatch().IsNull()));
        CHECK(logs.errors == errors);

        // 한 번이라도 같으면 다시 믿는다. 그 뒤의 불일치는 청할 까닭이 있다.
        change(false);
        CHECK(!describes("even after the whole state arrived"));
        change(true);
        CHECK((mismatches() == 3 && client.replication.TakeMismatch() == id));
        CHECK(client.Get<ReplicatedWriter>(id)->speed == speed);
    }
}

// 처음 만든 상태부터 다르면 청하지 않는다. 다시 받아도 같은 것이다.
TEST(NetReplication_NewObjectsThatDifferAreNotRequested) {
    ReplicationTypes types;
    LogCounter logs(types.allocator);
    ServerSide server(types, {.checksumInterval = 1});
    ClientSide client(types, {.checksum = true});
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedWriter>();
    (void)Register(server, {.root = root.Handle()});
    server.Pass();
    TestPacket packet;
    WritePacket(server, connection, packet);
    REQUIRE(packet.itemCount == 1);
    packet.body[packet.bytes - 3] ^= 0xFF;
    CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
    CHECK(client.stats.Total(StatReplChecksumMismatch) == 1);
    CHECK((client.replication.TakeMismatch().IsNull() && logs.errors == 1));
}

// 다른 객체가 목록보다 많아도 잃는 것이 없고, 같은 객체가 두 번 들지 않는다.
TEST(NetReplication_ManyMismatchesAreReportedInTurn) {
    constexpr usize Count = 1030;
    constexpr usize Listed = 1024;
    ReplicationTypes types;
    ServerSide server(types, {.checksumInterval = 1});
    ClientSide client(types, {.checksum = true});
    const uint32 connection = Connect(server);
    Array<RootRef<ReplicatedWriter>> roots(types.allocator);
    Array<NetObjectId> ids(types.allocator);
    for (usize index = 0; index < Count; ++index) {
        REQUIRE(roots.TryPushBack(server.Make<ReplicatedWriter>()));
        REQUIRE(ids.TryPushBack(Register(server, {.root = roots[index].Handle()})));
    }

    server.Pass();
    (void)Deliver(server, client, connection, NetMaxBodyBytes);
    // 받는 쪽 상태의 speed만 바꾼다. 서버는 gold를 바꿔 합을 보내게 한다.
    int32 gold = 0;
    const auto spoil = [&](usize from, usize to) noexcept {
        const int32 wrong = 1000 + ++gold;
        for (usize index = from; index < to; ++index) {
            const NetStateRef ref = client.replication.StateOf(ids[index], 0);
            const Span<const uint8> state = client.replication.Store().State(ref);
            CHECK(client.replication.Store().Type(ref)->Schema().Quantize(
                0, &wrong, Span<uint8>(const_cast<uint8*>(state.Data()), state.Size()),
                client.context));
            CHECK(server.Get(roots[index]).SetGold(gold));
        }

        server.Pass();
        (void)Deliver(server, client, connection, NetMaxBodyBytes);
    };
    const auto resend = [&](usize from, usize to) noexcept {
        for (usize index = from; index < to; ++index) {
            server.replication.Resend(connection, ids[index]);
        }

        (void)Deliver(server, client, connection, NetMaxBodyBytes);
    };
    const auto take = [&]() noexcept {
        usize taken = 0;
        while (!client.replication.TakeMismatch().IsNull()) {
            ++taken;
        }

        return taken;
    };

    spoil(0, Count);
    CHECK(client.stats.Total(StatReplChecksumMismatch) == Count);
    CHECK(take() == Listed);
    // 넘친 것은 다음 합에서 다시 알아챈다.
    resend(0, Count);
    spoil(0, Count);
    CHECK(take() == Listed);

    // 고쳐진 것이 목록을 채우고 있어도 새로 알아챈 것이 들어간다.
    resend(0, Count);
    spoil(0, Listed);
    resend(0, Listed);
    spoil(Listed, Count);
    CHECK(take() == Count - Listed);

    // 고쳐졌다가 다시 달라진 객체는 한 번만 든다.
    resend(0, Count);
    spoil(0, 1);
    resend(0, 1);
    spoil(0, 1);
    CHECK(take() == 1);
}

TEST(NetReplication_ChecksumsSkipWhatIsNotSent) {
    ReplicationTypes types;
    ServerSide server(types, {.checksumInterval = 1});
    ClientSide client(types, {.checksum = true});
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedModel>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    ReplicatedModel& model = server.Get(root);
    const auto change = [&](StringView field, int32 health) noexcept {
        model.health = health;
        server.Mark(root.Handle(), "health");
        server.Mark(root.Handle(), field);
        server.Pass();
        CHECK(Deliver(server, client, connection) == 1);
    };

    // 처음에만 가는 필드는 달라도 된다.
    model.team = 5;
    change("team", 1);
    CHECK(client.stats.Total(StatReplChecksumMismatch) == 0);

    // 이 연결에 보이지 않는 변경 뒤에도, 전체를 다시 받은 뒤에도 계속 견준다.
    const NetStateRef ref = client.replication.StateOf(id);
    const NetSchema& schema = client.replication.Store().Type(ref)->Schema();
    const Span<const uint8> state = client.replication.Store().State(ref);
    usize title = 0;
    while (!(schema.Fields()[title].name == StringView("title"))) {
        ++title;
    }

    for (uint32 round = 1; round <= 2; ++round) {
        ++model.ammo;
        server.Mark(root.Handle(), "ammo");
        server.Pass();
        (void)Deliver(server, client, connection);
        String wrong(types.allocator);
        REQUIRE(wrong.TryAssign("wrong"));
        REQUIRE(schema.Quantize(title, &wrong,
                                Span<uint8>(const_cast<uint8*>(state.Data()), state.Size()),
                                client.context));
        change("health", 10 + static_cast<int32>(round));
        CHECK(client.stats.Total(StatReplChecksumMismatch) == round);
        CHECK(client.replication.TakeMismatch() == id);
        server.replication.Resend(connection, id);
        CHECK(Deliver(server, client, connection) == 1);
        CHECK(Converged(server, client, connection, id));
    }
}

// 같은 순번 안에서 처음부터 다시 보낸 레코드를 잃으면, 앞서 받은 그 순번으로는 다 받은 것이 아니다.
TEST(NetReplication_ChecksumsKnowWhereSendingRestarted) {
    ReplicationTypes types;
    ServerSide server(types, {.checksumInterval = 1});
    ClientSide client(types, {.checksum = true});
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedModel>();
    ReplicatedModel& model = server.Get(root);
    model.velocity = Vec3d(0.0137, -0.51, 3.0); // 조종하는 쪽만 정밀한 값을 받는다
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    CHECK(Deliver(server, client, connection) == 1);
    REQUIRE(server.replication.SetController(id, connection));
    TestPacket lost;
    WritePacket(server, connection, lost);
    REQUIRE(lost.itemCount == 1);
    model.health = 3;
    server.Mark(root.Handle(), "health");
    server.Pass();
    TestPacket next;
    WritePacket(server, connection, next);
    REQUIRE(next.itemCount == 1);
    CHECK(ReadPacket(client, next.Body()) == ErrorCode::None);
    CHECK(!Converged(server, client, connection, id));
    CHECK(client.stats.Total(StatReplChecksumMismatch) == 0);
    Resolve(server, connection, lost, false);
    Resolve(server, connection, next, true);
    (void)Deliver(server, client, connection);
    CHECK(Converged(server, client, connection, id));

    // 다 받은 뒤에는 다시 견준다.
    model.health = 4;
    server.Mark(root.Handle(), "health");
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(client.stats.Total(StatReplChecksumMismatch) == 0);
}

TEST(NetReplication_FailedChangesLeaveNothing) {
    ReplicationTypes types;
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    {
        // 처음 부르는 때의 할당을 하나씩 실패시킨다. 실패한 뒤에도 같은 일이 된다.
        const auto retry = [&](auto&& attempt) noexcept {
            uint32 failures = 0;
            for (uint32 number = 1; number < 60; ++number) {
                failing.FailOnAttempt(number);
                const Result<void> done = attempt();
                failing.DisableFailure();
                if (done) {
                    break;
                }

                CHECK(done.Error() == ErrorCode::OutOfMemory);
                ++failures;
            }

            CHECK(failures != 0);
        };
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedModel>();
        auto part = server.Make<ReplicatedInventory>();
        REQUIRE(server.Get(part).order.TryPushBack(1));
        const NetObjectId id = Register(server, {.root = root.Handle()});
        server.Pass();
        NetGroupId group;
        retry([&]() noexcept {
            auto added = server.replication.AddGroup("Red");
            group = added ? added.Value() : NetGroupId{};
            return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        });
        retry(
            [&]() noexcept { return server.replication.SetGroupMember(group, connection, true); });
        retry([&]() noexcept { return server.replication.SetObjectGroup(id, group); });
        retry([&]() noexcept { return server.replication.SetFieldGroup(id, "Allies", group); });
        retry([&]() noexcept {
            return server.replication.SetFieldReplicated(
                root.Handle(), server.FieldId(root.Handle(), "health"), false);
        });
        retry([&]() noexcept {
            return server.replication.AddSubobject(id, part.Handle(), server.context);
        });
        server.Pass();
        (void)Deliver(server, client, connection, NetMaxBodyBytes);
        CHECK(Converged(server, client, connection, id,
                        {.group = group, .allies = group, .closed = "health"}));

        // 필드를 다시 켜는 데에는 메모리가 들지 않는다.
        REQUIRE(server.replication.SetFieldReplicated(
            part.Handle(), server.FieldId(part.Handle(), "order"), false));
        REQUIRE(server.replication.SetFieldReplicated(
            part.Handle(), server.FieldId(part.Handle(), "order"), true));
        failing.FailFromAttempt(1);
        CHECK(server.replication.BeginPass(++server.tick, server.context));
        failing.DisableFailure();
        CHECK(Deliver(server, client, connection, NetMaxBodyBytes) == 1);
        REQUIRE(server.Get(part).order.TryPushBack(3));
        server.Pass();
        CHECK(Deliver(server, client, connection, NetMaxBodyBytes) == 1);
        CHECK(client.Get<ReplicatedInventory>(id, 1)->order.Size() == 2);
        client.replication.Clear(client.context);
    }
}

TEST(NetReplication_BrokenStructuresDoNotBreakTheClient) {
    // 구성·역할·합이 실린 갱신과 메시지의 bit를 바꾸거나 자른다.
    ReplicationTypes types;
    ServerSide server(types, {.checksumInterval = 1});
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedInventory>();
    auto base = server.Make<ReplicatedWriter>();
    auto added = server.Make<ReplicatedWriter>();
    const NetBasePart subobjects[] = {{.object = base.Handle()}};
    const NetObjectId id = Register(server, {.root = root.Handle(), .subobjects = subobjects});
    server.Pass();
    TestPacket create;
    WritePacket(server, connection, create, NetMaxBodyBytes);
    REQUIRE(create.itemCount == 1);
    Resolve(server, connection, create, true);
    REQUIRE(server.replication.AddSubobject(id, added.Handle(), server.context));
    REQUIRE(server.replication.RemoveSubobject(base.Handle()));
    REQUIRE(server.replication.SetController(id, connection));
    server.Pass();
    TestPacket update;
    WritePacket(server, connection, update, NetMaxBodyBytes);
    REQUIRE(update.itemCount == 1);
    Resolve(server, connection, update, true);
    for (int32 value = 0; value < 400; ++value) {
        REQUIRE(server.Get(root).order.TryPushBack(value));
    }

    server.Pass();
    TestPacket none;
    WritePacket(server, connection, none, NetMaxBodyBytes);
    TestMessages messages(types.allocator);
    REQUIRE(server.replication.SendLargeRecords(connection, messages, server.context) == 1);
    const Span<const uint8> message = messages.Front();
    RandomStream random(6602);
    for (uint32 trial = 0; trial < 3000; ++trial) {
        ClientSide victim(types, {.checksum = true});
        CHECK(ReadPacket(victim, create.Body()) == ErrorCode::None);
        const bool large = trial % 2 == 0;
        uint8 body[4096];
        const Span<const uint8> source = large ? message : update.Body();
        REQUIRE(source.Size() <= sizeof(body));
        for (usize index = 0; index < source.Size(); ++index) {
            body[index] = source[index];
        }

        // 구성은 앞에 있다.
        const usize first = large ? 1 : TestLeadingBytes;
        for (uint32 flips = 1 + random.NextUInt32Below(3); flips != 0; --flips) {
            const usize bit = first * NetBitsPerByte + random.NextUInt32Below(40 * NetBitsPerByte);
            body[bit / NetBitsPerByte] ^= static_cast<uint8>(1u << (bit % NetBitsPerByte));
        }

        const usize bytes = trial % 5 == 0
                                ? random.NextUInt32Below(static_cast<uint32>(source.Size()))
                                : source.Size();
        const Span<const uint8> broken(body, bytes);
        const ErrorCode error =
            large ? ErrorOf(victim.replication.ReadMessage(broken, victim.context))
                  : ReadPacket(victim, broken);
        CHECK((error == ErrorCode::None || error == ErrorCode::CorruptData));
        CHECK(victim.replication.ApplyPending(victim.context, 0) == 0);
        victim.replication.Clear(victim.context);
        CHECK(victim.replication.Store().Count() == 0);
    }
}

} // namespace net_replication_feature_tests_file
} // namespace rocks::net::test
