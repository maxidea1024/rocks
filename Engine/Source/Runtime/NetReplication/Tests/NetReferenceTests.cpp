#include "../Private/NetClientReferences.h"
#include "NetReplicationTestSupport.h"
#include "NetValueTestSupport.h"

#include <TestSupport/NFailAllocator.h>
#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>

// 객체 참조와 이름·에셋·클래스가 연결을 지나는 시험이다(Docs/Design/GameNetworking 6.9·6.17절).
// 토큰 하나의 문법은 NetTokenTests, 대상의 기록은 NetReferenceIndexTests가 본다.
namespace rocks::net::test {
namespace net_reference_tests_file {

using namespace reflection_fixture;

constexpr usize WholePacket = 1200;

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

void Point(ServerSide& server, const RootRef<ReplicatedReferences>& from,
           ObjectHandle to) noexcept {
    server.Get(from).target = WeakObjectRef<Object>(to);
    server.Mark(from.Handle(), "target");
}

// 받는 쪽 객체의 target이 이것을 가리키는지다. 대상이 없으면 거짓이다.
bool PointsTo(ClientSide& client, NetObjectId from, const NetObjectReference& to) noexcept {
    const ReplicatedReferences* copy = client.Get<ReplicatedReferences>(from);
    const ObjectHandle expected = client.replication.Find(to);
    return copy != nullptr && !expected.IsNull() && copy->target.Handle() == expected;
}

bool PointsNowhere(ClientSide& client, NetObjectId from) noexcept {
    const ReplicatedReferences* copy = client.Get<ReplicatedReferences>(from);
    return copy != nullptr && copy->target.Handle().IsNull();
}

Name Intern(ReplicationTypes& types, StringView text) noexcept {
    auto name = types.names.TryIntern(text);
    CHECK(name);
    return name ? name.Value() : Name{};
}

void Entitle(ServerSide& server, const RootRef<ReplicatedReferences>& of, Name title) noexcept {
    server.Get(of).title = title;
    server.Mark(of.Handle(), "title");
}

bool HasText(NamePool& names, Name name, StringView text) noexcept {
    auto lease = names.Acquire(name);
    return lease && lease.Value().View() == text;
}

bool IsEntitled(ClientSide& client, NetObjectId id, StringView title) noexcept {
    const ReplicatedReferences* copy = client.Get<ReplicatedReferences>(id);
    return copy != nullptr && HasText(*client.registry.Names(), copy->title, title);
}

uint64 RecordsOf(const ServerSide& server, const ReplicationTypes& types, TypeId type) noexcept {
    return server.replication.Traffic(types.table.Find(type)).records;
}

TEST(NetReference_TargetsMayComeLaterAndLeave) {
    ReplicationTypes types;
    ServerSide server(types, {.maxObjects = 3}); // 자리가 둘이라 바로 다시 쓴다
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto from = server.Make<ReplicatedReferences>();
    auto to = server.Make<ReplicatedWriter>();
    Point(server, from, to.Handle());
    const NetObjectId id = Register(server, {.root = from.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    // 아직 복제하지 않는 객체는 null로 간다. 기다릴 대상도 아니다.
    CHECK((PointsNowhere(client, id) && client.replication.UnresolvedReferences() == 0));
    const Guid field = server.FieldId(from.Handle(), "target");
    CHECK(!client.replication.IsUnresolved(id, field));

    // 등록하면 가리키던 필드가 따라간다. 다만 이 연결에는 아직 보이지 않는다.
    const NetObjectId target =
        Register(server, {.root = to.Handle(), .filter = NetObjectFilter::OwnerOnly});
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK((PointsNowhere(client, id) && client.replication.UnresolvedReferences() == 1));
    CHECK(client.stats.Value(StatReplUnresolvedRefs) == 1.0);
    CHECK(client.replication.IsUnresolved(id, field));
    CHECK(!client.replication.IsUnresolved(id, server.FieldId(from.Handle(), "members")));
    CHECK((!client.replication.IsUnresolved(id, Guid{}) &&
           !client.replication.IsUnresolved(target, field) &&
           !client.replication.IsUnresolved(NetObjectId{}, field)));

    // 대상이 범위에 들고 나는 동안 가리키는 쪽은 다시 보내지 않는다.
    const uint64 records = RecordsOf(server, types, TypeIdOf<ReplicatedReferences>());
    ObjectHandle first{};
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(server.replication.SetOwner(target, connection));
        (void)Deliver(server, client, connection);
        CHECK(PointsTo(client, id, {.object = target}));
        CHECK(client.replication.UnresolvedReferences() == 0);
        CHECK(!client.replication.IsUnresolved(id, field));
        CHECK(!(client.replication.Find(target) == first));
        first = client.replication.Find(target);
        REQUIRE(server.replication.SetOwner(target, 0));
        (void)Deliver(server, client, connection);
        CHECK((PointsNowhere(client, id) && client.replication.UnresolvedReferences() == 1));
        CHECK(client.replication.IsUnresolved(id, field));
    }

    CHECK(RecordsOf(server, types, TypeIdOf<ReplicatedReferences>()) == records);

    // 등록을 풀면 null이 간다. 그 자리에 다시 온 객체를 옛 참조가 가리키지 않는다.
    server.replication.Unregister(target);
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK((PointsNowhere(client, id) && client.replication.UnresolvedReferences() == 0));
    CHECK(!client.replication.IsUnresolved(id, field));
    auto next = server.Make<ReplicatedWriter>();
    const NetObjectId reused = Register(server, {.root = next.Handle()});
    CHECK((reused.Index() == target.Index() && !(reused == target)));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(PointsNowhere(client, id));
    Point(server, from, next.Handle());
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(PointsTo(client, id, {.object = reused}));

    // 게임이 비운 것도 간다.
    Point(server, from, ObjectHandle{});
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(PointsNowhere(client, id));
}

// 배열과 맵의 필드는 원소 하나라도 대상을 기다리면 풀리지 않은 것이다.
TEST(NetReference_FieldsKnowTheirMissingTargets) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto from = server.Make<ReplicatedReferences>();
    auto shown = server.Make<ReplicatedWriter>();
    auto hidden = server.Make<ReplicatedWriter>();
    (void)Register(server, {.root = shown.Handle()});
    const NetObjectId later =
        Register(server, {.root = hidden.Handle(), .filter = NetObjectFilter::OwnerOnly});
    Point(server, from, shown.Handle());
    ReplicatedReferences& root = server.Get(from);
    REQUIRE(root.members.TryPushBack(WeakObjectRef<Object>(shown.Handle())));
    REQUIRE(root.members.TryPushBack(WeakObjectRef<Object>(hidden.Handle())));
    REQUIRE(root.named.InsertOrAssign(int32{1}, WeakObjectRef<Object>(shown.Handle())));
    server.Mark(from.Handle(), "members");
    server.Mark(from.Handle(), "named");
    const NetObjectId id = Register(server, {.root = from.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    const auto unresolved = [&](StringView field) noexcept {
        return client.replication.IsUnresolved(id, server.FieldId(from.Handle(), field));
    };
    CHECK((unresolved("members") && !unresolved("named") && !unresolved("target")));
    REQUIRE(server.replication.SetOwner(later, connection));
    (void)Deliver(server, client, connection);
    CHECK((!unresolved("members") && !unresolved("named") && !unresolved("target")));
}

TEST(NetReference_LostTargetsAreWaitedFor) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto from = server.Make<ReplicatedReferences>();
    auto to = server.Make<ReplicatedWriter>();
    const NetObjectId target = Register(server, {.root = to.Handle()});
    server.Pass();
    TestPacket lost;
    WritePacket(server, connection, lost);
    REQUIRE(lost.itemCount == 1);
    Point(server, from, to.Handle());
    const NetObjectId id = Register(server, {.root = from.Handle()});
    server.Pass();
    TestPacket packet;
    WritePacket(server, connection, packet);
    CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
    CHECK((PointsNowhere(client, id) && client.replication.UnresolvedReferences() == 1));
    Resolve(server, connection, lost, false);
    Resolve(server, connection, packet, true);
    (void)Deliver(server, client, connection);
    CHECK((PointsTo(client, id, {.object = target}) &&
           client.replication.UnresolvedReferences() == 0));

    // 기다리던 필드의 객체가 먼저 없어지면 기다림도 없어진다.
    auto hidden = server.Make<ReplicatedWriter>();
    (void)Register(server, {.root = hidden.Handle(), .filter = NetObjectFilter::OwnerOnly});
    Point(server, from, hidden.Handle());
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(client.replication.UnresolvedReferences() == 1);
    server.replication.Unregister(id);
    (void)Deliver(server, client, connection);
    CHECK(client.replication.UnresolvedReferences() == 0);
    client.replication.Clear(client.context);
    CHECK(client.replication.Store().Count() == 0);
}

// 서로 가리키는 객체를 모든 패킷 크기로, 앞뒤로 나뉘거나 함께 보낸다.
TEST(NetReference_CyclesResolveInAnyOrder) {
    ReplicationTypes types;
    for (usize capacity = 80; capacity < 400; capacity += 7) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        RootRef<ReplicatedReferences> roots[4];
        NetObjectId ids[4];
        for (usize index = 0; index < 4; ++index) {
            roots[index] = server.Make<ReplicatedReferences>();
            ids[index] = Register(server, {.root = roots[index].Handle()});
        }

        for (usize index = 0; index < 4; ++index) {
            ReplicatedReferences& root = server.Get(roots[index]);
            root.target = WeakObjectRef<Object>(roots[(index + 1) % 4].Handle());
            for (usize member = 0; member < 4; ++member) {
                const WeakObjectRef<Object> each(roots[member].Handle());
                REQUIRE(root.members.TryPushBack(each));
                REQUIRE(root.named.InsertOrAssign(static_cast<int32>(member), each));
            }
        }

        server.Pass();
        (void)Deliver(server, client, connection, capacity);
        CHECK(HasConverged(server, client, connection, ids));
        CHECK(client.replication.UnresolvedReferences() == 0);
        for (usize index = 0; index < 4; ++index) {
            CHECK(PointsTo(client, ids[index], {.object = ids[(index + 1) % 4]}));
            const ReplicatedReferences& copy = *client.Get<ReplicatedReferences>(ids[index]);
            REQUIRE(copy.members.Size() == 4 && copy.named.Count() == 4);
            for (usize member = 0; member < 4; ++member) {
                const ObjectHandle expected = client.replication.Find(ids[member]);
                CHECK(copy.members[member].Handle() == expected);
                CHECK(copy.named.Find(static_cast<int32>(member))->Handle() == expected);
            }
        }

        // 하나가 없어지면 컨테이너 안에서도 그것만 null이 된다. 원소의 자리는 남는다.
        server.replication.Unregister(ids[2]);
        server.Pass();
        (void)Deliver(server, client, connection, capacity);
        const ReplicatedReferences& copy = *client.Get<ReplicatedReferences>(ids[0]);
        REQUIRE(copy.members.Size() == 4 && copy.named.Count() == 4);
        CHECK((copy.members[2].Handle().IsNull() && copy.named.Find(2)->Handle().IsNull()));
        CHECK(copy.members[3].Handle() == client.replication.Find(ids[3]));
        CHECK(PointsNowhere(client, ids[1]));
    }
}

TEST(NetReference_PartsAreTargetsToo) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto from = server.Make<ReplicatedReferences>();
    auto root = server.Make<ReplicatedWriter>();
    auto base = server.Make<ReplicatedWriter>();
    auto added = server.Make<ReplicatedWriter>();
    const NetBasePart subobjects[] = {{.object = base.Handle()}};
    const NetObjectId id = Register(server, {.root = from.Handle()});
    const NetObjectId target = Register(server, {.root = root.Handle(), .subobjects = subobjects});
    CHECK(server.replication.FindReference(root.Handle()) == NetObjectReference{.object = target});
    const NetObjectReference basePart = server.replication.FindReference(base.Handle());
    CHECK((basePart == NetObjectReference{.object = target, .part = 1}));
    CHECK(server.replication.FindReference(added.Handle()).IsNull());

    Point(server, from, base.Handle());
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(PointsTo(client, id, basePart));
    CHECK(!(client.replication.Find(basePart) == client.replication.Find(target)));
    CHECK(client.replication.Find({.object = target, .part = 2}).IsNull());

    // 더하기 전부터 가리키던 필드는 더하면 따라간다.
    Point(server, from, added.Handle());
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(PointsNowhere(client, id));
    REQUIRE(server.replication.AddSubobject(target, added.Handle(), server.context));
    const NetObjectReference addedPart = server.replication.FindReference(added.Handle());
    CHECK(addedPart.part > NetObjectReference::AddedPart);
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(PointsTo(client, id, addedPart));
    CHECK((server.replication.HasPart(basePart) && server.replication.HasPart(addedPart)));

    // 받는 쪽은 부분이 없어진 것만으로 null로 둔다. 가리키는 필드는 아직 오지 않았다.
    const Guid field = server.FieldId(from.Handle(), "target");
    REQUIRE(server.replication.SetFieldReplicated(from.Handle(), field, false));
    REQUIRE(server.replication.RemoveSubobject(added.Handle()));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK((PointsNowhere(client, id) && client.replication.UnresolvedReferences() == 1));
    REQUIRE(server.replication.SetFieldReplicated(from.Handle(), field, true));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK((PointsNowhere(client, id) && client.replication.UnresolvedReferences() == 0));

    // 다시 더한 것은 다른 부분이다.
    REQUIRE(server.replication.AddSubobject(target, added.Handle(), server.context));
    const NetObjectReference again = server.replication.FindReference(added.Handle());
    CHECK((!again.IsNull() && !(again == addedPart)));
    CHECK((server.replication.HasPart(again) && !server.replication.HasPart(addedPart)));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK((PointsTo(client, id, again) && client.replication.Find(addedPart).IsNull()));

    // 앞의 기본 부분이 빠져도 남은 부분의 번호는 그대로다.
    REQUIRE(server.replication.RemoveSubobject(base.Handle()));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(server.replication.FindReference(added.Handle()) == again);
    CHECK((PointsTo(client, id, again) && client.replication.Find(basePart).IsNull()));
    CHECK((server.replication.HasPart(again) && !server.replication.HasPart(basePart)));
}

TEST(NetReference_StoppedObjectsKeepTheirOwnParts) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto stopped = server.Make<ReplicatedReferences>();
    auto part = server.Make<ReplicatedWriter>();
    auto other = server.Make<ReplicatedReferences>();
    const NetBasePart subobjects[] = {{.object = part.Handle()}};
    Point(server, stopped, part.Handle());
    REQUIRE(server.Get(stopped).members.TryPushBack(WeakObjectRef<Object>(other.Handle())));
    Point(server, other, stopped.Handle());
    const NetObjectId id = Register(server, {.root = stopped.Handle(), .subobjects = subobjects});
    const NetObjectId otherId = Register(server, {.root = other.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    const ReplicatedReferences* copy = client.Get<ReplicatedReferences>(id);
    REQUIRE(copy != nullptr);
    const ObjectHandle root = client.replication.Find(id);
    const ObjectHandle partCopy = client.replication.Find({.object = id, .part = 1});
    CHECK((copy->target.Handle() == partCopy && PointsTo(client, otherId, {.object = id})));

    // 멈추는 때에 처음 담는 값에도 자기 자신과 부분과 다른 객체가 남는다. 남이 멈춘 객체를
    // 가리키던 것은 null이 된다.
    Point(server, stopped, stopped.Handle());
    REQUIRE(server.Get(stopped).members.TryPushBack(WeakObjectRef<Object>(part.Handle())));
    server.Mark(stopped.Handle(), "members");
    server.replication.StopReplication(id, server.context);
    server.Pass();
    (void)Deliver(server, client, connection); // 마지막 값
    (void)Deliver(server, client, connection); // 끊는 기록
    CHECK((client.host.detached == 1 && client.host.lastDetached == root));
    REQUIRE(copy->members.Size() == 2);
    CHECK((copy->target.Handle() == root && copy->members[1].Handle() == partCopy));
    CHECK(copy->members[0].Handle() == client.replication.Find(otherId));
    CHECK(client.replication.UnresolvedReferences() == 0);
    CHECK(PointsNowhere(client, otherId));
    CHECK((client.replication.Find(id).IsNull() && client.replication.ObjectCount() == 1));
}

// 이름 표가 서로 다른 두 프로세스다. 상대의 이름을 이쪽에 새로 만든다.
TEST(NetReference_NamesAssetsAndClassesArrive) {
    ReplicationTypes types;
    NamePool names(types.allocator);
    REQUIRE(names.Initialize());
    REQUIRE(names.TryIntern("Something else"));
    ServerSide server(types, {.checksumInterval = 1});
    ClientSide client(types, {.checksum = true}, nullptr, &names);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedReferences>();
    ReplicatedReferences& source = server.Get(root);
    source.title = Intern(types, "Sword_12");
    source.icon.asset = AssetId{Guid{11, 12}};
    REQUIRE(source.icon.objectPath.TryAssign("Icon"));
    source.kind = ClassRef<ReplicatedModel>(TypeIdOf<ReplicatedModelChild>());
    for (const StringView text : {"zeta", "Alpha", "mid_3", "mid_20"}) {
        REQUIRE(source.tags.Add(Intern(types, text)));
        REQUIRE(source.history.TryPushBack(Intern(types, text)));
    }

    REQUIRE(source.history.TryPushBack(Name{}));
    const NetObjectId id = Register(server, {.root = root.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);
    const ReplicatedReferences* copy = client.Get<ReplicatedReferences>(id);
    REQUIRE(copy != nullptr);
    CHECK(IsEntitled(client, id, "Sword_12"));
    CHECK((copy->icon.asset == AssetId{Guid{11, 12}} && copy->icon.objectPath.View() == "Icon"));
    CHECK(copy->kind.Id() == TypeIdOf<ReplicatedModelChild>());
    REQUIRE(copy->history.Size() == 5 && copy->tags.Count() == 4);
    CHECK((HasText(names, copy->history[0], "zeta") && HasText(names, copy->history[2], "mid_3")));
    CHECK(copy->history[4].IsNone());
    CHECK(copy->tags.Contains(names.TryIntern("mid_20").Value()));

    // 원소 하나만 바꿔도 번호로 이어진다.
    REQUIRE(source.history.TryRemoveAt(1));
    REQUIRE(source.tags.Erase(Intern(types, "zeta")));
    server.Mark(root.Handle(), "tags");
    source.title = Name{};
    source.icon = SoftObjectRef<>(types.allocator);
    source.kind = ClassRef<ReplicatedModel>();
    for (const StringView field : {"title", "icon", "kind"}) {
        server.Mark(root.Handle(), field);
    }

    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK((copy->title.IsNone() && copy->icon.IsNull() && copy->kind.Id() == Guid{}));
    CHECK((copy->history.Size() == 4 && HasText(names, copy->history[1], "mid_3")));
    CHECK((copy->tags.Count() == 3 && !copy->tags.Contains(names.TryIntern("zeta").Value())));

    // 상태의 합은 이름의 번호가 아니라 내용으로 낸다.
    CHECK(client.stats.Total(StatReplChecksumMismatch) == 0);
    CHECK(client.stats.Total(StatReplApplyRejected) == 0);
}

struct TokenRig {
    explicit TokenRig(const NetServerReplicationDesc& desc = {}) noexcept
        : names(types.allocator), server(types, desc), client(types, {}, nullptr, &names) {
        REQUIRE(names.Initialize());
        connection = Connect(server);
        for (usize index = 0; index < 3; ++index) {
            roots[index] = server.Make<ReplicatedReferences>();
            ids[index] = Register(server, {.root = roots[index].Handle()});
        }

        Pass();
        (void)Deliver(server, client, connection);
    }

    void Pass() noexcept {
        CHECK(server.replication.BeginPass(++server.tick, server.context));
    }

    // 지난번 뒤로 실은 내용의 byte 수다.
    uint64 NewBytes() noexcept {
        const uint64 total = server.stats.Total(StatReplTokenBytes);
        const uint64 added = total - countedBytes;
        countedBytes = total;
        return added;
    }

    TestPacket Send(usize capacity = WholePacket, usize items = TestLedgerItems) noexcept {
        TestPacket packet;
        WritePacket(server, connection, packet, capacity, items);
        CHECK(packet.bytes != 0);
        return packet;
    }

    void Receive(const TestPacket& packet) noexcept {
        CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
    }

    ReplicationTypes types;
    NamePool names;
    ServerSide server;
    ClientSide client;
    uint32 connection = 0;
    RootRef<ReplicatedReferences> roots[3];
    NetObjectId ids[3];
    uint64 countedBytes = 0;
};

constexpr StringView LongName = "A name of forty bytes, more than a token";
constexpr uint64 LongNameBytes = 40;

TEST(NetReference_TokensAreDefinedUntilTheyArrive) {
    TokenRig rig;
    const Name title = Intern(rig.types, LongName);
    CHECK(rig.NewBytes() == 0);

    // 한 frame 안에서는 한 번만 정의한다.
    Entitle(rig.server, rig.roots[0], title);
    Entitle(rig.server, rig.roots[1], title);
    rig.Pass();
    const TestPacket lost = rig.Send();
    CHECK(lost.itemCount == 3); // 레코드 둘과 토큰 하나
    const uint64 once = rig.NewBytes();
    CHECK((once >= LongNameBytes && once < LongNameBytes * 2));
    CHECK(rig.server.stats.Value(StatReplTokens) == 1.0); // 번호는 보내기 전에 담을 때 받는다

    // 도착했는지 모르면 다음 frame도 정의한다. 앞의 것이 사라졌어도 읽힌다.
    Entitle(rig.server, rig.roots[2], title);
    rig.Pass();
    CHECK(rig.server.stats.Value(StatReplTokens) == 1.0);
    const TestPacket next = rig.Send();
    CHECK(rig.NewBytes() == once);
    rig.Receive(next);
    CHECK(IsEntitled(rig.client, rig.ids[2], LongName));

    // 잃은 것이 확정되면 다시 보낸다. 아직 도착한 정의를 모른다.
    Resolve(rig.server, rig.connection, lost, false);
    const TestPacket again = rig.Send();
    CHECK(rig.NewBytes() == once);
    rig.Receive(again);
    CHECK(IsEntitled(rig.client, rig.ids[0], LongName));

    // 도착한 것을 알면 번호만 싣는다. 뒤늦은 손실은 이것을 바꾸지 않는다.
    Resolve(rig.server, rig.connection, next, true);
    Resolve(rig.server, rig.connection, again, false);
    const TestPacket known = rig.Send();
    CHECK((rig.NewBytes() == 0 && known.itemCount == 2));
    rig.Receive(known);
    Resolve(rig.server, rig.connection, known, true);
    CHECK(rig.server.replication.IsSettled(rig.connection));
    CHECK((IsEntitled(rig.client, rig.ids[0], LongName) &&
           IsEntitled(rig.client, rig.ids[1], LongName)));

    // 다른 연결은 스스로 받는다.
    ClientSide second(rig.types, {}, nullptr, &rig.names);
    const uint32 connection = Connect(rig.server);
    (void)Deliver(rig.server, second, connection);
    CHECK(rig.NewBytes() == once);
    CHECK(IsEntitled(second, rig.ids[1], LongName));
}

TEST(NetReference_ReusedConnectionsLearnTheTokensAgain) {
    TokenRig rig;
    Entitle(rig.server, rig.roots[0], Intern(rig.types, LongName));
    rig.Pass();
    (void)Deliver(rig.server, rig.client, rig.connection);
    CHECK(rig.NewBytes() >= LongNameBytes);
    rig.server.replication.RemoveConnection(rig.connection);
    CHECK(Connect(rig.server) == rig.connection);
    ClientSide next(rig.types, {}, nullptr, &rig.names);
    (void)Deliver(rig.server, next, rig.connection);
    CHECK((rig.NewBytes() >= LongNameBytes && IsEntitled(next, rig.ids[0], LongName)));

    // 받는 쪽이 처음으로 돌아가면 다른 서버의 같은 번호도 받는다.
    ServerSide other(rig.types);
    auto root = other.Make<ReplicatedReferences>();
    Entitle(other, root, Intern(rig.types, "Other"));
    const NetObjectId id = Register(other, {.root = root.Handle()});
    const uint32 connection = Connect(other);
    other.Pass();
    next.replication.Clear(next.context);
    (void)Deliver(other, next, connection);
    CHECK(IsEntitled(next, id, "Other"));
}

// 다른 이름 표의 이름처럼 이쪽이 읽을 수 없는 값은 보내지 않는다. 전의 값이 남는다.
TEST(NetReference_ForeignNamesAreNotSent) {
    TokenRig rig;
    const Name title = Intern(rig.types, LongName);
    Entitle(rig.server, rig.roots[0], title);
    rig.Pass();
    (void)Deliver(rig.server, rig.client, rig.connection);
    Entitle(rig.server, rig.roots[0], rig.names.TryIntern("Foreign").Value());
    rig.server.Get(rig.roots[0]).count = 3;
    rig.server.Mark(rig.roots[0].Handle(), "count");
    rig.Pass();
    (void)Deliver(rig.server, rig.client, rig.connection);
    CHECK(IsEntitled(rig.client, rig.ids[0], LongName));
    CHECK(rig.client.Get<ReplicatedReferences>(rig.ids[0])->count == 3);
}

// 장부에 적을 자리가 없으면 번호 없이 싣는다. 그래서 다음에도 내용이 필요하다.
TEST(NetReference_DefinitionsNeedLedgerSpace) {
    TokenRig rig;
    const Name title = Intern(rig.types, LongName);
    Entitle(rig.server, rig.roots[0], title);
    rig.Pass();
    const TestPacket full = rig.Send(WholePacket, 1);
    CHECK((full.itemCount == 1 && rig.NewBytes() >= LongNameBytes));
    rig.Receive(full);
    Resolve(rig.server, rig.connection, full, true);
    CHECK(IsEntitled(rig.client, rig.ids[0], LongName));
    Entitle(rig.server, rig.roots[1], title);
    rig.Pass();
    (void)Deliver(rig.server, rig.client, rig.connection);
    CHECK((rig.NewBytes() >= LongNameBytes && IsEntitled(rig.client, rig.ids[1], LongName)));
    Entitle(rig.server, rig.roots[2], title);
    rig.Pass();
    (void)Deliver(rig.server, rig.client, rig.connection);
    CHECK((rig.NewBytes() == 0 && IsEntitled(rig.client, rig.ids[2], LongName)));
}

// 이름을 더 받을 수 없는 것은 기다려서 풀리지 않는다. 다시 읽어도 되는 오류와 달라야 한다.
TEST(NetReference_NamesBeyondTheLimitEndTheConnection) {
    ReplicationTypes types;
    NamePool names(types.allocator);
    REQUIRE(names.Initialize());
    ServerSide server(types);
    ClientSide client(types, {.maxNewNames = 1}, nullptr, &names);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedReferences>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    Entitle(server, root, Intern(types, "First"));
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(IsEntitled(client, id, "First"));
    Entitle(server, root, Intern(types, "Second"));
    server.Pass();
    TestPacket packet;
    WritePacket(server, connection, packet, WholePacket);
    REQUIRE(packet.bytes != 0);
    CHECK(ReadPacket(client, packet.Body()) == ErrorCode::CapacityExceeded);
    CHECK((names.Stats().entryCount == 1 && IsEntitled(client, id, "First")));
}

// 보낼 수 없는 값이라 전의 상태가 남아도, 그 안에서 등록이 풀린 대상은 null이 된다.
TEST(NetReference_RejectedFieldsForgetLostTargets) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedReferences>();
    auto kept = server.Make<ReplicatedWriter>();
    auto lost = server.Make<ReplicatedWriter>();
    auto lostToo = server.Make<ReplicatedWriter>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    const NetObjectId keptId = Register(server, {.root = kept.Handle()});
    const NetObjectId lostId = Register(server, {.root = lost.Handle()});
    const NetObjectId lostTooId = Register(server, {.root = lostToo.Handle()});
    ReplicatedReferences& source = server.Get(root);
    for (const ObjectHandle object : {kept.Handle(), lost.Handle(), lostToo.Handle()}) {
        REQUIRE(source.members.TryPushBack(WeakObjectRef<Object>(object)));
        REQUIRE(source.named.InsertOrAssign(static_cast<int32>(source.members.Size()),
                                            WeakObjectRef<Object>(object)));
    }

    server.Mark(root.Handle(), "members");
    server.Pass();
    (void)Deliver(server, client, connection);
    const ReplicatedReferences* copy = client.Get<ReplicatedReferences>(id);
    REQUIRE((copy != nullptr && copy->members.Size() == 3 && copy->named.Count() == 3));
    while (source.members.Size() < 9) {
        REQUIRE(source.members.TryPushBack(WeakObjectRef<Object>()));
    }

    for (int32 key = 10; key < 10 + 1024; ++key) {
        REQUIRE(source.named.InsertOrAssign(key, WeakObjectRef<Object>()));
    }

    server.Mark(root.Handle(), "members");
    server.Pass();
    server.replication.Unregister(lostId);
    server.replication.Unregister(lostTooId);
    server.Pass();
    (void)Deliver(server, client, connection);
    const uint32 late = Connect(server);
    ClientSide second(types);
    (void)Deliver(server, second, late);
    for (ClientSide* each : {&client, &second}) {
        copy = each->Get<ReplicatedReferences>(id);
        REQUIRE(copy != nullptr);
        const ObjectHandle expected = each->replication.Find(keptId);
        REQUIRE((!expected.IsNull() && copy->members.Size() == 3 && copy->named.Count() == 3));
        CHECK((copy->members[0].Handle() == expected && copy->members[1].Handle().IsNull() &&
               copy->members[2].Handle().IsNull()));
        CHECK((copy->named.Find(1)->Handle() == expected &&
               copy->named.Find(2)->Handle().IsNull() && copy->named.Find(3)->Handle().IsNull()));
        CHECK(each->replication.UnresolvedReferences() == 0);
    }

    // 보낼 수 있게 되면 지금 값이 간다.
    source.members.Clear();
    source.named.Clear();
    server.Mark(root.Handle(), "members");
    server.Pass();
    (void)Deliver(server, client, connection);
    copy = client.Get<ReplicatedReferences>(id);
    CHECK((copy->members.IsEmpty() && copy->named.Count() == 0));
}

// 메모리가 없어 담지 못한 값은 거절된 값이 아니다. 없어진 대상을 지우는 것으로 끝내지 않는다.
TEST(NetReference_UnrecordedFieldsAreNotForgotten) {
    SystemAllocator network;
    rocks::test::NFailAllocator failing(network);
    ScopedNetAllocatorOverride scope(failing);
    bool failed = true;
    for (uint32 attempt = 1; failed; ++attempt) {
        ReplicationTypes types;
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto root = server.Make<ReplicatedReferences>();
        auto kept = server.Make<ReplicatedWriter>();
        auto lost = server.Make<ReplicatedWriter>();
        const NetObjectId id = Register(server, {.root = root.Handle()});
        const NetObjectId keptId = Register(server, {.root = kept.Handle()});
        const NetObjectId lostId = Register(server, {.root = lost.Handle()});
        ReplicatedReferences& source = server.Get(root);
        REQUIRE(source.members.TryPushBack(WeakObjectRef<Object>(lost.Handle())));
        server.Mark(root.Handle(), "members");
        server.Pass();
        (void)Deliver(server, client, connection);
        server.replication.Unregister(lostId);
        REQUIRE(source.members.TryPushBack(WeakObjectRef<Object>(kept.Handle())));
        server.Mark(root.Handle(), "members");
        failing.FailOnAttempt(attempt);
        const auto passed = server.replication.BeginPass(++server.tick, server.context);
        failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        CHECK((passed || passed.Error() == ErrorCode::OutOfMemory));
        server.Pass();
        (void)Deliver(server, client, connection);
        const ReplicatedReferences* copy = client.Get<ReplicatedReferences>(id);
        REQUIRE((copy != nullptr && copy->members.Size() == 2));
        CHECK((copy->members[0].Handle().IsNull() &&
               copy->members[1].Handle() == client.replication.Find(keptId)));
    }
}

TEST(NetReference_FullTokenTablesSendContents) {
    for (const uint32 limit : {0u, 1u}) {
        TokenRig rig({.maxTokens = limit});
        const StringView titles[] = {"First", "Second", "Third"};
        for (uint32 round = 0; round < 3; ++round) {
            for (usize index = 0; index < 3; ++index) {
                Entitle(rig.server, rig.roots[index],
                        Intern(rig.types, titles[(index + round) % 3]));
            }

            rig.Pass();
            (void)Deliver(rig.server, rig.client, rig.connection);
            for (usize index = 0; index < 3; ++index) {
                CHECK(IsEntitled(rig.client, rig.ids[index], titles[(index + round) % 3]));
            }
        }

        CHECK(rig.server.stats.Total(StatReplTokensFull) == (limit == 0 ? 9u : 6u));
        CHECK(rig.server.stats.Value(StatReplTokens) == static_cast<double>(limit));
    }
}

// 패킷에 들어가지 않아 되돌린 레코드의 정의는 없던 것이다. 상대가 받은 적이 없다.
TEST(NetReference_RolledBackRecordsDefineNothing) {
    TokenRig rig;
    const Name title = Intern(rig.types, LongName);
    ReplicatedReferences& large = rig.server.Get(rig.roots[0]);
    REQUIRE(large.history.TryPushBack(title));
    char text[] = "A name of forty bytes, more than a 00000";
    for (uint32 number = 0; number < 60; ++number) {
        text[sizeof(text) - 3] = static_cast<char>('A' + number / 10);
        text[sizeof(text) - 2] = static_cast<char>('A' + number % 10);
        REQUIRE(large.history.TryPushBack(Intern(rig.types, text)));
    }

    Entitle(rig.server, rig.roots[1], title);
    rig.Pass();
    const TestPacket small = rig.Send();
    CHECK(small.itemCount == 2);
    const uint64 once = rig.NewBytes();
    CHECK((once >= LongNameBytes && once < LongNameBytes * 2));
    rig.Receive(small);
    CHECK(IsEntitled(rig.client, rig.ids[1], LongName));

    // 다른 것이 앞에 있던 패킷에 들어가지 않은 것은 빈 패킷에 다시 써 본 뒤에 큰 레코드가 된다.
    CHECK(small.more);
    TestPacket whole;
    WritePacket(rig.server, rig.connection, whole, WholePacket);
    CHECK((whole.bytes == 0 && !whole.more && rig.NewBytes() == 0));

    // 큰 레코드의 메시지는 스스로 정의하고, 상대가 처리한 뒤에야 번호를 안다.
    TestMessages messages(rig.types.allocator);
    CHECK(rig.server.replication.SendLargeRecords(rig.connection, messages, rig.server.context) ==
          1);
    CHECK(rig.NewBytes() >= LongNameBytes * 61);
    Entitle(rig.server, rig.roots[2], large.history[5]);
    rig.Pass();
    const TestPacket early = rig.Send();
    CHECK(rig.NewBytes() >= LongNameBytes);
    rig.Receive(early);
    CHECK(messages.DeliverNext(rig.server, rig.client, rig.connection));
    const ReplicatedReferences* copy = rig.client.Get<ReplicatedReferences>(rig.ids[0]);
    REQUIRE(copy != nullptr && copy->history.Size() == 61);
    CHECK(HasText(rig.names, copy->history[0], LongName));
    Resolve(rig.server, rig.connection, small, true);
    Resolve(rig.server, rig.connection, early, true);
    for (usize index = 0; index < 3; ++index) {
        Entitle(rig.server, rig.roots[index], large.history[40 + index]);
    }

    rig.Pass();
    (void)Deliver(rig.server, rig.client, rig.connection);
    CHECK(rig.NewBytes() == 0);
    CHECK(copy->title == copy->history[40]);
}

// World마다 새 복제를 만든다. 같은 연결을 이어 더해도 앞 World에서 보낸 것의 결말은 새 기록에 들지
// 않는다.
TEST(NetReference_NextWorldsIgnoreOldFates) {
    TokenRig old;
    Entitle(old.server, old.roots[0], Intern(old.types, "Old world"));
    old.Pass();
    (void)Deliver(old.server, old.client, old.connection);
    Entitle(old.server, old.roots[1], Intern(old.types, "Old name"));
    old.Pass();
    TestPacket late = old.Send();
    late.number = 5;
    old.Receive(late); // 이 패킷의 결말은 World가 바뀐 뒤에 온다
    for (uint32 number = 0; number < 400; ++number) {
        REQUIRE(old.server.Get(old.roots[2]).history.TryPushBack(Intern(old.types, LongName)));
    }

    old.Pass();
    TestPacket noticed;
    WritePacket(old.server, old.connection, noticed, WholePacket);
    TestMessages messages(old.types.allocator);
    REQUIRE(old.server.replication.SendLargeRecords(old.connection, messages, old.server.context) ==
            1);

    ServerSide next(old.types, {.worldEpoch = 1});
    ClientSide client(old.types, {.worldEpoch = 17}); // 하위 4 bit가 같으면 같은 World다
    auto added = next.replication.AddConnection(6);
    REQUIRE(added);
    const uint32 connection = added.Value();
    CHECK(connection == old.connection);
    const StringView titles[] = {"New world", "New name", "Another"};
    RootRef<ReplicatedReferences> roots[3];
    NetObjectId ids[3];
    for (usize index = 0; index < 3; ++index) {
        roots[index] = next.Make<ReplicatedReferences>();
        Entitle(next, roots[index], Intern(old.types, titles[index]));
        ids[index] = Register(next, {.root = roots[index].Handle()});
    }

    // 앞 World의 frame과 메시지는 건너뛴다.
    CHECK(ReadPacket(client, late.Body()) == ErrorCode::None);
    CHECK(client.replication.ReadMessage(messages.Front(), client.context));
    CHECK((client.stats.Total(StatReplEpochSkipped) == 2 && client.replication.ObjectCount() == 0));

    next.Pass();
    TestPacket lost;
    WritePacket(next, connection, lost, WholePacket);
    lost.number = 6;
    Resolve(next, connection, late, true);
    next.replication.OnMessageDelivered(connection, messages.FrontSequence());
    for (const NetObjectId id : ids) {
        CHECK(next.replication.RecordState(connection, id) == NetRecordState::Creating);
    }

    // 결말을 받아들였으면 객체의 생성이나 이름의 정의가 빠진다.
    Resolve(next, connection, lost, false);
    for (uint64 number = 7; number < 20; ++number) {
        TestPacket packet;
        WritePacket(next, connection, packet, WholePacket);
        if (packet.bytes == 0) {
            break;
        }

        packet.number = number;
        CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
        Resolve(next, connection, packet, true);
    }

    for (usize index = 0; index < 3; ++index) {
        CHECK(IsEntitled(client, ids[index], titles[index]));
    }

    CHECK(next.replication.IsSettled(connection));
}

// 살피는 일은 무엇을 가리키는지의 기록을 바꾸지 않는다. 바꾸면 옛 대상이 없어질 때 필드를 다시
// 담지 않는다.
TEST(NetReference_VerifyDirtyKeepsTheRecordedTargets) {
    ReplicationTypes types;
    ObjectRegistry registry(types.allocator, types.types, {0x4e525645, 1});
    const ObjectAccessContext access = registry.OwnerAccess();
    NetStateStore store;
    NetStateCapture capture(registry, access, types.schemas, store);
    REQUIRE(capture.TryAttach());
    auto weak =
        registry.NewObject<ReplicatedReferences>(access, TypeIdOf<ReplicatedReferences>(), {}, {});
    auto strong = registry.NewObject<ReplicatedLinks>(access, TypeIdOf<ReplicatedLinks>(), {}, {});
    auto first = registry.NewObject<ReplicatedWriter>(access, TypeIdOf<ReplicatedWriter>(), {}, {});
    auto second =
        registry.NewObject<ReplicatedWriter>(access, TypeIdOf<ReplicatedWriter>(), {}, {});
    REQUIRE((weak && strong && first && second));
    const ObjectHandle before = first.Value().Handle();
    const ObjectHandle after = second.Value().Handle();
    const ObjectHandle holder = strong.Value().Handle();
    PlainReferences references(&types.names);
    const NetValueContext context{.references = &references};
    auto weakRef = capture.Add(weak.Value().Handle(), NetStateOrigin::Spawned, context);
    auto strongRef = capture.Add(holder, NetStateOrigin::Spawned, context);
    REQUIRE((weakRef && strongRef));
    {
        auto value = registry.Resolve<ReplicatedReferences>(access, weak.Value().Handle());
        REQUIRE(value);
        value.Value().Get().Value()->target = WeakObjectRef<Object>(before);
    }

    auto links = registry.Resolve<ReplicatedLinks>(access, holder);
    REQUIRE(links);
    ReplicatedLinks& held = *links.Value().Get().Value();
    REQUIRE(registry.SetReference(access, holder, held.target, before));
    REQUIRE(registry.AddElement(access, holder, held.slots));
    REQUIRE(
        registry.SetElementReference(access, holder, held.slots, 0, held.slots[0].item, before));
    REQUIRE(capture.Capture(1, context));
    CHECK((!store.IsDirty(weakRef.Value()) && !store.IsDirty(strongRef.Value())));

    // 표시 없이 바꾼다.
    auto value = registry.Resolve<ReplicatedReferences>(access, weak.Value().Handle());
    REQUIRE(value);
    value.Value().Get().Value()->target = WeakObjectRef<Object>(after);
    held.slots[0].count = 5;
    const auto missed = capture.VerifyDirty(1, context);
    CHECK((missed && missed.Value() == 2));
    CHECK((!store.IsDirty(weakRef.Value()) && !store.IsDirty(strongRef.Value())));
    capture.MarkUsers(after);
    CHECK((!store.IsDirty(weakRef.Value()) && !store.IsDirty(strongRef.Value())));
    capture.MarkUsers(before);
    CHECK((store.IsDirty(weakRef.Value()) && store.IsDirty(strongRef.Value())));
}

// 검사는 번호를 주지 않고 표가 찬 것도 세지 않는다. 표시하면 그때 번호를 받는다.
TEST(NetReference_VerifyDirtyDefinesNothing) {
    for (const uint32 limit : {0u, 8u}) {
        TokenRig rig({.maxTokens = limit});
        const Name title = Intern(rig.types, LongName);
        rig.server.Get(rig.roots[0]).title = title;
        rig.server.Get(rig.roots[0]).kind =
            ClassRef<ReplicatedModel>(TypeIdOf<ReplicatedModelChild>());
        for (uint32 round = 0; round < 3; ++round) {
            const auto missed = rig.server.replication.VerifyDirty(1, rig.server.context);
            CHECK((missed && missed.Value() != 0));
        }

        rig.Pass();
        CHECK((rig.server.stats.Value(StatReplTokens) == 0.0 &&
               rig.server.stats.Total(StatReplTokensFull) == 0));
        Entitle(rig.server, rig.roots[0], title);
        rig.Pass();
        CHECK(rig.server.stats.Value(StatReplTokens) == (limit == 0 ? 0.0 : 1.0));
        CHECK(rig.server.stats.Total(StatReplTokensFull) == (limit == 0 ? 1u : 0u));
    }
}

// 참조와 이름도 표시 없이 바꾸면 찾아낸다. 살펴보는 일이 상태나 사용 기록을 바꾸지 않는다.
TEST(NetReference_VerifyDirtyFindsUnmarkedReferences) {
    ReplicationTypes types;
    ObjectRegistry registry(types.allocator, types.types, {0x4e525644, 1});
    const ObjectAccessContext access = registry.OwnerAccess();
    NetStateStore store;
    {
        NetStateCapture capture(registry, access, types.schemas, store);
        REQUIRE(capture.TryAttach());
        auto root = registry.NewObject<ReplicatedReferences>(
            access, TypeIdOf<ReplicatedReferences>(), {}, {});
        auto target =
            registry.NewObject<ReplicatedWriter>(access, TypeIdOf<ReplicatedWriter>(), {}, {});
        REQUIRE(root && target);
        const ObjectHandle object = root.Value().Handle();
        auto borrowed = registry.Resolve<ReplicatedReferences>(access, object);
        REQUIRE(borrowed);
        ReplicatedReferences& value = *borrowed.Value().Get().Value();
        PlainReferences references(&types.names);
        const NetValueContext context{.references = &references};
        REQUIRE(capture.Add(object, NetStateOrigin::Spawned, context));
        REQUIRE(capture.Capture(1, context));
        const auto missed = [&]() noexcept {
            auto found = capture.VerifyDirty(1, context);
            CHECK(found);
            return found ? found.Value() : NumericLimits<uint32>::Max();
        };
        CHECK(missed() == 0);

        const WeakObjectRef<Object> there(target.Value().Handle());
        value.target = there;
        CHECK((missed() == 1 && missed() == 1));
        REQUIRE(value.members.TryPushBack(there));
        value.title = Intern(types, "Unmarked");
        REQUIRE(value.tags.Add(Intern(types, "Tag")));
        value.icon.asset = AssetId{Guid{7, 1}};
        value.kind = ClassRef<ReplicatedModel>(TypeIdOf<ReplicatedModel>());
        CHECK(missed() == 6);
        // 스스로 표시하는 컨테이너는 놓친 것이 아니다.
        REQUIRE(value.named.InsertOrAssign(1, there));
        REQUIRE(value.history.TryPushBack(value.title));
        CHECK(missed() == 6);

        capture.MarkAllDirty(object);
        CHECK(missed() == 0);
        REQUIRE(capture.Capture(2, context));
        CHECK(missed() == 0);
        references.nameError = ErrorCode::Unsupported; // 비교할 값이 없으면 세지 않는다
        value.title = Name{};
        value.title = Intern(types, "Another");
        CHECK(missed() == 0);
        capture.Remove(object);
    }

    CHECK(registry.Shutdown(access));
}

// 상대가 보낸 클래스도 믿지 않는다. 그 필드만 null이 되고 나머지는 온다.
TEST(NetReference_WrongClassesBecomeNull) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedReferences>();
    ReplicatedReferences& source = server.Get(root);
    const NetObjectId id = Register(server, {.root = root.Handle()});
    source.kind = ClassRef<ReplicatedModel>(TypeIdOf<ReplicatedModelChild>());
    server.Mark(root.Handle(), "kind");
    server.Pass();
    (void)Deliver(server, client, connection);
    const ReplicatedReferences* copy = client.Get<ReplicatedReferences>(id);
    REQUIRE((copy != nullptr && copy->kind.Id() == TypeIdOf<ReplicatedModelChild>()));

    // 파생이 아닌 클래스와 이쪽에 없는 클래스다.
    const TypeId wrong[] = {TypeIdOf<ReplicatedWriter>(), Guid{91, 92}};
    for (usize index = 0; index < 2; ++index) {
        source.kind = ClassRef<ReplicatedModel>(wrong[index]);
        source.count = static_cast<int32>(index) + 1;
        server.Mark(root.Handle(), "kind");
        server.Mark(root.Handle(), "count");
        server.Pass();
        (void)Deliver(server, client, connection);
        CHECK((copy->kind.IsNull() && copy->count == source.count));
        CHECK(client.stats.Total(StatReplApplyRejected) == static_cast<double>(index + 1));
        CHECK(client.replication.ApplyPending(client.context, 0) == 0);
    }

    source.kind = ClassRef<ReplicatedModel>(TypeIdOf<ReplicatedModel>());
    server.Mark(root.Handle(), "kind");
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK(copy->kind.Id() == TypeIdOf<ReplicatedModel>());
}

// 서버의 저장된 값에 남은 폐기된 클래스는 이쪽에서도 같은 값이다.
TEST(NetReference_DeprecatedClassesAreKept) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedReferences>();
    const NetObjectId id = Register(server, {.root = root.Handle()});
    TypeSchema deprecated = GeneratedType<ReplicatedModelChild>::Schema();
    deprecated.flags |= static_cast<uint32>(TypeFlags::Deprecated);
    REQUIRE(types.types.RegisterRevision(types.modelChildToken, deprecated,
                                         GeneratedType<ReplicatedModelChild>::Ops()));
    server.Get(root).kind = ClassRef<ReplicatedModel>(TypeIdOf<ReplicatedModelChild>());
    server.Mark(root.Handle(), "kind");
    server.Pass();
    (void)Deliver(server, client, connection);
    const ReplicatedReferences* copy = client.Get<ReplicatedReferences>(id);
    REQUIRE(copy != nullptr);
    CHECK(copy->kind.Id() == TypeIdOf<ReplicatedModelChild>());
    CHECK(client.stats.Total(StatReplApplyRejected) == 0);
}

// 같은 잘못이 되풀이돼도 로그를 채우지 않는다. 수는 계속 센다.
TEST(NetReference_RejectionsAreReportedALimitedNumberOfTimes) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto root = server.Make<ReplicatedReferences>();
    (void)Register(server, {.root = root.Handle()});
    LogCounter logs(types.allocator);
    constexpr uint32 Rounds = 100;
    constexpr uint32 Reported = 64;
    for (uint32 round = 0; round < Rounds; ++round) {
        server.Get(root).kind = ClassRef<ReplicatedModel>(Guid{91, round + 1});
        server.Mark(root.Handle(), "kind");
        server.Pass();
        (void)Deliver(server, client, connection);
    }

    CHECK(client.stats.Total(StatReplApplyRejected) == Rounds);
    CHECK(logs.errors == Reported + 1); // 더는 남기지 않는다는 것까지
    CHECK(client.replication.ObjectCount() == 1);

    // 처음부터 다시 받으면 다시 알린다.
    client.replication.Clear(client.context);
    ClientSide again(types);
    const uint32 next = Connect(server);
    (void)Deliver(server, again, next);
    CHECK(logs.errors == Reported + 2);
    again.replication.Clear(again.context);
    server.replication.RemoveConnection(next);
    const uint32 last = Connect(server);
    (void)Deliver(server, again, last);
    CHECK(logs.errors == Reported + 3);
}

// 한 까닭의 로그가 넘쳐도 다른 까닭은 남는다.
TEST(NetReference_EachKindOfRejectionIsReported) {
    ReplicationTypes types;
    ClientSide client(types);
    NetClientReferences references(client.replication, client.registry, client.host.access, nullptr,
                                   8, 8);
    LogCounter logs(types.allocator);
    constexpr NetApplyRejection Rejections[] = {
        NetApplyRejection::Class, NetApplyRejection::Reference, NetApplyRejection::Field};
    for (uint32 pass = 1; pass <= 2; ++pass) {
        logs.errors = 0;
        for (const NetApplyRejection rejection : Rejections) {
            uint32 reported = 0;
            for (uint32 round = 0; round < 200; ++round) {
                reported += references.ShouldReport(rejection) ? 1 : 0;
            }

            CHECK(reported == 64);
        }

        CHECK(logs.errors == 3); // 까닭마다 더는 남기지 않는다고 한 번 알린다
        references.Reset();
    }
}

TEST(NetReference_UnreplicatedTypesAreReportedOnce) {
    ReplicationTypes types;
    REQUIRE(GeneratedType<ReplicatedOwner>::Register(types.types));
    LogCounter logs(types.allocator);
    ServerSide server(types);
    auto from = server.Make<ReplicatedReferences>();
    auto first = server.Make<ReplicatedOwner>();
    auto second = server.Make<ReplicatedOwner>();
    auto later = server.Make<ReplicatedWriter>();
    (void)Register(server, {.root = from.Handle()});
    // 곧 등록할 수도 있는 객체는 알리지 않는다.
    Point(server, from, later.Handle());
    server.Pass();
    CHECK(logs.warnings == 0);
    Point(server, from, first.Handle());
    server.Pass();
    CHECK(logs.warnings == 1);
    Point(server, from, second.Handle());
    server.Pass();
    CHECK(logs.warnings == 1);
}

// 송신 패스마다 하는 일을 시각만 정해 부른다.
struct MissingTargets {
    explicit MissingTargets(ReplicationTypes& types, Span<const Guid> allowed = {}) noexcept
        : text(types.allocator), logs(types.allocator, &text),
          server(types, {.allowedMissing = allowed}), from(server.Make<ReplicatedReferences>()),
          id(Register(server, {.root = from.Handle()})) {
        At(0);
    }

    // 이 시각까지 남은 경고의 수다.
    uint32 At(uint64 seconds) noexcept {
        server.Pass();
        server.replication.ReportMissingTargets(seconds * 1'000'000'000);
        return logs.warnings;
    }

    String text;
    LogCounter logs;
    ServerSide server;
    RootRef<ReplicatedReferences> from;
    NetObjectId id;
};

// 배포 빌드에서는 찾지 않는다.
constexpr uint32 Reported = IsReleaseBuild ? 0 : 1;

TEST(NetReference_LastingMissingTargetsAreReportedOnce) {
    ReplicationTypes types;
    MissingTargets watch(types);
    auto to = watch.server.Make<ReplicatedWriter>();
    Point(watch.server, watch.from, to.Handle());
    CHECK(watch.At(1) == 0);
    CHECK(watch.At(6) == 0); // 처음 보았다
    CHECK(watch.At(10) == 0);
    CHECK(watch.At(11) == Reported);
    CHECK(watch.At(30) == Reported);
    if (!IsReleaseBuild) {
        CHECK(watch.text.Contains("target of a ", StringComparison::CaseSensitive));
        CHECK(watch.text.Contains("(#1.0) refers to a ", StringComparison::CaseSensitive));
        CHECK(watch.text.Contains("for more than 5 seconds", StringComparison::CaseSensitive));
        CHECK(watch.text.Contains("refers to a ReplicatedWriter that is not replicated",
                                  StringComparison::CaseSensitive));
        CHECK(watch.text.Contains("'net.object' tells why an actor",
                                  StringComparison::CaseSensitive));
    }

    // 같은 타입의 같은 필드는 다시 알리지 않는다. 다른 필드는 알린다.
    auto second = watch.server.Make<ReplicatedReferences>();
    (void)Register(watch.server, {.root = second.Handle()});
    Point(watch.server, second, to.Handle());
    CHECK((watch.At(40) == Reported && watch.At(50) == Reported));
    REQUIRE(watch.server.Get(watch.from).members.TryPushBack(WeakObjectRef<Object>(to.Handle())));
    watch.server.Mark(watch.from.Handle(), "members");
    CHECK((watch.At(60) == Reported && watch.At(70) == 2 * Reported));
    CHECK(watch.logs.errors == 0);
}

TEST(NetReference_TargetsThatArriveOrEndAreNotReported) {
    ReplicationTypes types;
    MissingTargets watch(types);
    ServerSide& server = watch.server;

    // 두 번 훑는 사이에 등록했다.
    auto late = server.Make<ReplicatedWriter>();
    Point(server, watch.from, late.Handle());
    CHECK(watch.At(5) == 0);
    (void)Register(server, {.root = late.Handle()});
    CHECK((watch.At(10) == 0 && watch.At(20) == 0));

    // 게임이 없앤 객체다. null이 맞는 값이다.
    auto gone = server.Make<ReplicatedWriter>();
    Point(server, watch.from, gone.Handle());
    CHECK(watch.At(25) == 0);
    gone.Reset();
    REQUIRE(server.registry.Collect(server.access));
    CHECK((watch.At(30) == 0 && watch.At(40) == 0));

    // 다른 것을 가리켰다가 돌아왔으면 처음부터 다시 잰다.
    auto away = server.Make<ReplicatedWriter>();
    Point(server, watch.from, away.Handle());
    CHECK(watch.At(45) == 0);
    Point(server, watch.from, late.Handle());
    CHECK(watch.At(46) == 0);
    Point(server, watch.from, away.Handle());
    CHECK(watch.At(50) == 0);
    CHECK(watch.At(55) == Reported);
}

// 필드가 빠졌거나 가리키는 객체가 없어지면 볼 것이 없다. 표에 없는 타입은 처음에 이미 알렸다.
TEST(NetReference_AllowedAndUnknownTargetsAreNotReportedAgain) {
    ReplicationTypes types;
    REQUIRE(GeneratedType<ReplicatedOwner>::Register(types.types));
    Guid allowed[1];
    auto type = types.types.Acquire(TypeIdOf<ReplicatedReferences>());
    REQUIRE(type);
    for (const FieldSchema& field : type.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView("target")) {
            allowed[0] = field.id;
        }
    }

    MissingTargets watch(types, allowed);
    allowed[0] = Guid{}; // 복사해 두었다
    ServerSide& server = watch.server;
    auto to = server.Make<ReplicatedWriter>();
    Point(server, watch.from, to.Handle());
    CHECK((watch.At(5) == 0 && watch.At(10) == 0 && watch.At(20) == 0));

    auto unknown = server.Make<ReplicatedOwner>();
    REQUIRE(server.Get(watch.from).members.TryPushBack(WeakObjectRef<Object>(unknown.Handle())));
    server.Mark(watch.from.Handle(), "members");
    CHECK(watch.At(25) == 1);
    CHECK((watch.At(30) == 1 && watch.At(40) == 1));

    auto brief = server.Make<ReplicatedReferences>();
    const NetObjectId id = Register(server, {.root = brief.Handle()});
    REQUIRE(server.Get(brief).members.TryPushBack(WeakObjectRef<Object>(to.Handle())));
    server.Mark(brief.Handle(), "members");
    CHECK(watch.At(45) == 1);
    server.replication.Unregister(id);
    CHECK((watch.At(50) == 1 && watch.At(60) == 1));
}

// 읽거나 쓰는 동안 어느 할당이 실패해도 다시 하면 같아진다.
TEST(NetReference_AllocationFailuresRecover) {
    ReplicationTypes types;
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    uint32 failures = 0;
    bool failed = true;
    for (uint32 attempt = 1; failed; ++attempt) {
        failed = false;
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        RootRef<ReplicatedReferences> roots[2] = {server.Make<ReplicatedReferences>(),
                                                  server.Make<ReplicatedReferences>()};
        auto late = server.Make<ReplicatedWriter>();
        NetObjectId ids[3];
        for (usize index = 0; index < 2; ++index) {
            ReplicatedReferences& root = server.Get(roots[index]);
            root.target = WeakObjectRef<Object>(late.Handle());
            root.title = Intern(types, LongName);
            for (usize member = 0; member < 2; ++member) {
                REQUIRE(root.members.TryPushBack(WeakObjectRef<Object>(roots[member].Handle())));
                REQUIRE(root.tags.Add(Intern(types, member == 0 ? "red" : "blue")));
            }

            ids[index] = Register(server, {.root = roots[index].Handle()});
        }

        ids[2] = Register(server, {.root = late.Handle(), .filter = NetObjectFilter::OwnerOnly});
        const auto exchange = [&](uint32 failAt) noexcept {
            failing.FailOnAttempt(failAt);
            const auto passed = server.replication.BeginPass(++server.tick, server.context);
            CHECK((passed || passed.Error() == ErrorCode::OutOfMemory));
            TestPacket packet;
            WritePacket(server, connection, packet, WholePacket);
            const ErrorCode error =
                packet.bytes == 0 ? ErrorCode::None : ReadPacket(client, packet.Body());
            CHECK((error == ErrorCode::None || error == ErrorCode::OutOfMemory));
            failed = failed || failing.Attempts() >= failAt;
            failures += error == ErrorCode::OutOfMemory ? 1 : 0;
            failing.DisableFailure();
            Resolve(server, connection, packet, error == ErrorCode::None);
        };
        exchange(attempt);
        // 대상이 나타나 다시 쓰는 길과 사라지는 길도 지난다.
        REQUIRE(server.replication.SetOwner(ids[2], connection));
        exchange(attempt);
        REQUIRE(server.replication.SetOwner(ids[2], 0));
        exchange(attempt);
        REQUIRE(server.replication.SetOwner(ids[2], connection));
        for (uint32 round = 0; round < 3; ++round) {
            server.Pass();
            (void)client.replication.ApplyPending(client.context, 0);
            (void)Deliver(server, client, connection, WholePacket);
        }

        CHECK(HasConverged(server, client, connection, ids));
        CHECK(client.replication.UnresolvedReferences() == 0);
        for (usize index = 0; index < 2; ++index) {
            CHECK(PointsTo(client, ids[index], {.object = ids[2]}));
            CHECK(IsEntitled(client, ids[index], LongName));
            const ReplicatedReferences& copy = *client.Get<ReplicatedReferences>(ids[index]);
            CHECK((copy.members.Size() == 2 &&
                   copy.members[1].Handle() == client.replication.Find(ids[1])));
        }

        // 서버의 기록에 빠진 것이 있으면 대상을 뺄 때 다시 보내지 않는다.
        server.replication.Unregister(ids[2]);
        for (uint32 round = 0; round < 2; ++round) {
            server.Pass();
            (void)Deliver(server, client, connection, WholePacket);
        }

        CHECK((PointsNowhere(client, ids[0]) && PointsNowhere(client, ids[1])));
        CHECK(client.replication.UnresolvedReferences() == 0);
        client.replication.Clear(client.context);
        CHECK(client.replication.UnresolvedReferences() == 0);
    }

    CHECK(failures != 0);
}

// 대상이 나타나거나 없어질 때 가리키던 필드를 모두 고치는 데에는 메모리가 들지 않는다.
TEST(NetReference_RewritingUsersNeedsNoMemory) {
    ReplicationTypes types;
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    constexpr usize Users = 40;
    bool done = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; !done; ++attempt) {
        ServerSide server(types);
        ClientSide client(types);
        const uint32 connection = Connect(server);
        auto to = server.Make<ReplicatedWriter>();
        const NetObjectId target =
            Register(server, {.root = to.Handle(), .filter = NetObjectFilter::OwnerOnly});
        RootRef<ReplicatedReferences> roots[Users];
        NetObjectId ids[Users];
        // 하나씩 보내 받는 쪽이 한꺼번에 많은 객체를 다룬 적이 없게 한다.
        for (usize index = 0; index < Users; ++index) {
            roots[index] = server.Make<ReplicatedReferences>();
            Point(server, roots[index], to.Handle());
            ids[index] = Register(server, {.root = roots[index].Handle()});
            server.Pass();
            (void)Deliver(server, client, connection);
        }

        REQUIRE(server.replication.SetOwner(target, connection));
        TestPacket packet;
        WritePacket(server, connection, packet);
        failing.FailOnAttempt(attempt);
        const ErrorCode error = ReadPacket(client, packet.Body());
        failing.DisableFailure();
        CHECK((error == ErrorCode::None || error == ErrorCode::OutOfMemory));
        done = error == ErrorCode::None && client.replication.ApplyPending(client.context, 0) == 0;
        failures += error == ErrorCode::None ? 0 : 1;
        Resolve(server, connection, packet, error == ErrorCode::None);
        (void)Deliver(server, client, connection);
        (void)client.replication.ApplyPending(client.context, 0);
        CHECK(client.replication.UnresolvedReferences() == 0);
        for (const NetObjectId id : ids) {
            CHECK(PointsTo(client, id, {.object = target}));
        }

        REQUIRE(server.replication.SetOwner(target, 0));
        WritePacket(server, connection, packet);
        failing.FailFromAttempt(1);
        CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
        failing.DisableFailure();
        CHECK(client.replication.UnresolvedReferences() == Users);
        for (const NetObjectId id : ids) {
            CHECK(PointsNowhere(client, id));
        }

        done = done || failures > 30;
    }

    CHECK(failures != 0);
}

// 어떤 bit를 바꾸거나 잘라도 죽지 않는다.
TEST(NetReference_BrokenFramesAreRejected) {
    TokenRig rig;
    for (usize index = 0; index < 3; ++index) {
        ReplicatedReferences& root = rig.server.Get(rig.roots[index]);
        Point(rig.server, rig.roots[index], rig.roots[(index + 1) % 3].Handle());
        Entitle(rig.server, rig.roots[index], Intern(rig.types, "Common"));
        REQUIRE(root.members.TryPushBack(WeakObjectRef<Object>(rig.roots[0].Handle())));
        REQUIRE(root.tags.Add(Intern(rig.types, "Red")));
        REQUIRE(root.tags.Add(Intern(rig.types, "Blue")));
        root.icon.asset = AssetId{Guid{3, index + 1}};
        for (const StringView field : {"members", "tags", "icon"}) {
            rig.server.Mark(rig.roots[index].Handle(), field);
        }
    }

    rig.server.replication.Resend(rig.connection, rig.ids[0]);
    rig.Pass();
    const TestPacket packet = rig.Send();
    ClientSide start(rig.types);
    ServerSide& server = rig.server;
    const uint32 connection = Connect(server);
    TestPacket create;
    WritePacket(server, connection, create, WholePacket);
    REQUIRE(create.bytes != 0);
    RandomStream random(6117);
    uint32 rejected = 0;
    for (uint32 trial = 0; trial < 4000; ++trial) {
        ClientSide victim(rig.types);
        const TestPacket& source = trial % 2 == 0 ? packet : create;
        if (trial % 2 == 0) {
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
        CHECK((error == ErrorCode::None || error == ErrorCode::CorruptData));
        rejected += error == ErrorCode::CorruptData ? 1 : 0;
        CHECK(victim.replication.ApplyPending(victim.context, 0) == 0);
        victim.replication.Clear(victim.context);
        CHECK((victim.replication.Store().Count() == 0 &&
               victim.replication.UnresolvedReferences() == 0));
    }

    CHECK(rejected > 1000);
}

} // namespace net_reference_tests_file
} // namespace rocks::net::test
