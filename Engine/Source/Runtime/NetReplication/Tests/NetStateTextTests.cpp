#include "../Private/NetStateTextParts.h"
#include "NetPlaceTestSupport.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetStateText.h>
#include <TestSupport/NFailAllocator.h>

// 복제 객체와 상태를 글로 쓰는 규칙의 시험이다(Docs/Design/GameNetworking 6.42–6.44절).
namespace rocks::net::test {
namespace net_state_text_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;

constexpr uint64 MillisecondNs = 1'000'000;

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

// 글 하나와 그 안을 보는 도우미다.
struct Page {
    bool Has(StringView part) const noexcept {
        return text.View().Contains(part, StringComparison::CaseSensitive);
    }

    // name 필드의 줄이다. 없으면 비어 있다.
    StringView Field(StringView name) const noexcept {
        StringBuilder<64> key(system);
        CHECK(key.TryAppendFormat(" {} = ", name));
        return LineWith(key.View());
    }

    StringView LineWith(StringView part) const noexcept {
        for (usize at = 0; at < Lines(); ++at) {
            if (Line(at).Contains(part, StringComparison::CaseSensitive)) {
                return Line(at);
            }
        }

        return StringView();
    }

    usize Lines() const noexcept {
        usize count = 0;
        for (usize at = 0; at < text.ByteCount(); ++at) {
            count += text.View().Data()[at] == '\n';
        }

        return count;
    }

    StringView Line(usize number) const noexcept {
        StringView rest = text.View();
        StringView line;
        for (usize at = 0; at <= number; ++at) {
            if (!rest.Split("\n", line, rest)) {
                return StringView();
            }
        }

        return line;
    }

    // 앞의 세 줄을 뺀 것이다. 두 쪽의 dump에서 같아야 한다.
    StringView Body() const noexcept {
        StringView rest = text.View();
        StringView line;
        for (usize at = 0; at < 3; ++at) {
            CHECK(rest.Split("\n", line, rest));
        }

        return rest;
    }

    mutable SystemAllocator system;
    StringBuilder<2048> text{system};
};

const Page& Describe(Page& page, ServerSide& server, NetObjectId id,
                     const NetObjectTextOptions& options = {}) noexcept {
    page.text.Clear();
    CHECK(server.replication.DescribeObject(id, options, server.context, page.text));
    return page;
}

const Page& Describe(Page& page, const ClientSide& client, NetObjectId id,
                     const NetObjectTextOptions& options = {}) noexcept {
    page.text.Clear();
    CHECK(client.replication.DescribeObject(id, options, page.text));
    return page;
}

bool Has(StringView line, StringView part) noexcept {
    return line.Contains(part, StringComparison::CaseSensitive);
}

TEST(NetStateText_QuotesHostileText) {
    Page page;
    AppendQuoted(page.text, "Main \"Door\"\n\t\\ \xE2\x80\xAE\x1B[31m \xEB\xAC\xB8");
    CHECK(page.text.View() ==
          StringView("\"Main \\\"Door\\\"\\n\\t\\\\ \\u{202e}\\u{1b}[31m \xEB\xAC\xB8\""));
    page.text.Clear();
    AppendObjectId(page.text, NetObjectId(12, 3));
    AppendObjectId(page.text.Append(" "), NetObjectId{});
    CHECK(page.text.View() == StringView("#12.3 null"));
}

// 연결마다 무엇을 알고 무엇을 기다리는지다.
TEST(NetStateText_ServerObjectShowsEveryConnection) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 member = Connect(server);
    const uint32 stranger = Connect(server);
    auto group = server.replication.AddGroup("Red");
    REQUIRE(group);
    REQUIRE(server.replication.SetGroupMember(group.Value(), member, true));
    auto root = server.Make<ReplicatedWriter>();
    REQUIRE(server.Get(root).SetSpeed(7));
    const NetObjectId id = Register(server, {.root = root.Handle(), .group = group.Value()});
    Page page;
    Describe(page, server, id, {.label = "Main \"Door\""});
    CHECK(page.Has("ReplicatedWriter \"Main \\\"Door\\\"\" server, pass 0\n"));
    CHECK(page.Has("  filter Always, keep out of scope no, required no, owner 0, controller 0, "
                   "group \"Red\"\n"));
    CHECK(page.Has("waits for the first send pass\n"));
    CHECK(page.Has("  conn 1: Creating, sent 0, acked 0"));
    CHECK(page.Has("  conn 2: None (not in group \"Red\")\n"));

    server.Pass();
    TestPacket packet;
    WritePacket(server, member, packet);
    Describe(page, server, id);
    CHECK(page.Has("changed at 1\n"));
    CHECK(page.Has("  conn 1: Creating, sent 1, acked 0"));
    CHECK(page.Has(", in flight 1\n"));
    CHECK(Has(page.Field("speed"), " speed = 7 @1"));
    CHECK(ReadPacket(client, packet.Body()) == ErrorCode::None);
    Resolve(server, member, packet, true);
    Describe(page, server, id);
    CHECK(page.Has("  conn 1: Present, sent 1, acked 1"));
    CHECK(page.Has(", in flight 0 (up to date)\n"));

    // 바뀌었지만 아직 담지 않은 것이다.
    REQUIRE(server.Get(root).SetSpeed(8));
    Describe(page, server, id);
    CHECK(Has(page.Field("speed"), " speed = 7 @1 (dirty)"));
    server.Pass();
    // 한 연결만 보면 보이는 필드에 *, 아직 모르는 필드에 +가 붙는다. 연결 번호는 바꿔 보인다.
    const uint32 shown[] = {41, 42};
    Describe(page, server, id, {.connection = member, .shownConnections = shown});
    CHECK(page.Field("speed").StartsWith("  *+"));
    CHECK(Has(page.Field("speed"), " speed = 8 @2"));
    CHECK(page.Field("rank").StartsWith("  * "));
    CHECK((page.Has("  conn 41: Present, sent 1") && !page.Has("conn 42") && !page.Has("conn 1:")));
    CHECK(!page.Has("up to date"));

    // 표시하지 않고 쓴 필드와 닫은 필드다.
    server.Get(root).gold = 9;
    REQUIRE(server.replication.SetFieldReplicated(root.Handle(),
                                                  server.FieldId(root.Handle(), "rank"), false));
    Describe(page, server, id, {.connection = member});
    CHECK(Has(page.Field("gold"), " gold = 0 "));
    CHECK(Has(page.Field("gold"), "(changed without being marked)"));
    CHECK(page.Field("rank").StartsWith("    "));
    CHECK(Has(page.Field("rank"), "(closed)"));
    CHECK(!Has(page.Field("speed"), "without being marked"));

    // 복제를 끝내면 아는 연결이 마지막 값을 받을 때까지 남는다. 표시한 것만 마지막 값이 된다.
    server.Mark(root.Handle(), "gold");
    server.replication.StopReplication(id, server.context);
    Describe(page, server, id);
    CHECK(page.Has("replication stopped; 1 connections still need the last values\n"));
    CHECK(Has(page.Field("gold"), " gold = 9 "));
    CHECK(!page.Has("without being marked"));
    CHECK(page.Has("  conn 2: None (the object has ended, not in group \"Red\")\n"));
    server.Pass();
    for (uint32 round = 0; round < 3; ++round) {
        (void)Deliver(server, client, member);
    }

    CHECK(server.replication.IdAt(id.Index()).IsNull());
    page.text.Clear();
    const auto gone = server.replication.DescribeObject(id, {}, server.context, page.text);
    CHECK((!gone && gone.Error() == ErrorCode::NotFound && page.text.IsEmpty()));
    CHECK(!server.replication.DescribeObject(NetObjectId{}, {}, server.context, page.text));
    CHECK(stranger == 2);
}

// 소유자의 것, 끝난 것, 받는 쪽에 없는 것을 가리키는 필드다.
TEST(NetStateText_ServerObjectExplainsWhatIsMissing) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 owner = Connect(server);
    (void)Connect(server);
    auto target = server.Make<ReplicatedWriter>();
    auto root = server.Make<ReplicatedReferences>();
    server.Get(root).target = WeakObjectRef<Object>(target.Handle());
    const NetObjectId id = Register(
        server, {.root = root.Handle(), .filter = NetObjectFilter::OwnerOnly, .owner = owner});
    server.Pass();
    Page page;
    Describe(page, server, id);
    CHECK(page.Has("filter OwnerOnly, "));
    CHECK(page.Has("  conn 2: None (owner only)\n"));
    CHECK(Has(page.Field("target"), " target = null "));
    CHECK(Has(page.Field("target"), "(refers to an object that is not replicated)"));

    // 가리킨 것이 등록되면 다음 패스에 번호가 된다.
    const NetObjectId other = Register(server, {.root = target.Handle()});
    server.Pass();
    (void)Deliver(server, client, owner);
    Describe(page, server, id);
    StringBuilder<64> named(page.system);
    AppendObjectId(named.Append(" target = "), other);
    CHECK(Has(page.Field("target"), named.View()));
    CHECK(!page.Has("not replicated"));

    server.replication.Unregister(id);
    CHECK(server.replication.IdAt(id.Index()) == id);
    Describe(page, server, id);
    CHECK(page.Has("  ended; 1 connections have not confirmed it\n"));
    CHECK(page.Has("  conn 1: Destroying, "));
    CHECK(page.Has("(destroyed)\n"));
    CHECK(page.Has("  conn 2: None (the object has ended"));
}

// 받는 쪽은 어디까지 만들었고 무엇을 받지 못했는지다.
TEST(NetStateText_ClientObjectShowsWhatArrived) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    const uint32 connection = Connect(server);
    auto model = server.Make<ReplicatedModel>();
    server.Get(model).ammo = 30;
    const NetObjectId id = Register(server, {.root = model.Handle()});
    auto hidden = server.Make<ReplicatedWriter>();
    const NetObjectId secret =
        Register(server, {.root = hidden.Handle(), .filter = NetObjectFilter::OwnerOnly});
    auto links = server.Make<ReplicatedReferences>();
    server.Get(links).target = WeakObjectRef<Object>(hidden.Handle());
    const NetObjectId pointing = Register(server, {.root = links.Handle()});
    server.Pass();
    (void)Deliver(server, client, connection);

    Page page;
    Describe(page, client, id, {.label = "Crate"});
    CHECK(page.Has("ReplicatedModel \"Crate\" client, pass 1\n"));
    CHECK(page.Has("  role Observing, owned no, created yes, started yes\n"));
    CHECK(page.Has("fields, received at 1\n"));
    CHECK(Has(page.Field("health"), " health = 100 @1"));
    CHECK(Has(page.Field("ammo"), " ammo = (never received)"));
    CHECK(!page.Has("waits"));

    // 이쪽에 보내지 않는 객체를 가리킨다.
    Describe(page, client, pointing);
    StringBuilder<64> named(page.system);
    AppendObjectId(named.Append(" target = "), secret);
    CHECK(Has(page.Field("target"), named.View()));
    CHECK(Has(page.Field("target"), "(refers to an object that is not here)"));
    CHECK(client.replication.IdAt(secret.Index()).IsNull());

    // 소유하게 되면 다음 레코드에 온다.
    REQUIRE(server.replication.SetOwner(id, connection));
    server.Pass();
    (void)Deliver(server, client, connection);
    Describe(page, client, id);
    CHECK(page.Has("owned yes"));
    CHECK(Has(page.Field("ammo"), " ammo = 30 @"));

    // 서버가 놓은 객체다.
    server.replication.StopReplication(id, server.context);
    server.Pass();
    (void)Deliver(server, client, connection);
    CHECK((client.host.detached == 1 && client.replication.IdAt(id.Index()) == id));
    Describe(page, client, id);
    CHECK(page.Has("  the server stopped replicating it and left it here\n"));
    CHECK(page.Lines() == 2);
    page.text.Clear();
    CHECK(client.replication.DescribeState(page.text));
    CHECK(!page.Has("ReplicatedModel"));
    page.text.Clear();
    const auto unknown = client.replication.DescribeObject(NetObjectId(900, 1), {}, page.text);
    CHECK((!unknown && unknown.Error() == ErrorCode::NotFound));
}

// 만들지 못하는 객체와 부모를 기다리는 객체는 까닭과 시간, 막은 객체를 말한다.
TEST(NetStateText_ClientObjectExplainsItsWait) {
    ReplicationTypes types;
    PlaceRig rig(types);
    const uint32 parent = rig.Add(0, 3);
    TestPacket lost;
    rig.Write(lost);
    const uint32 child = rig.Add(parent, 4);
    const uint32 grandchild = rig.Add(child, 5);
    CHECK(rig.Exchange() == ErrorCode::None);
    CHECK((rig.Apply() == 2 && rig.Apply(2000) == 2));
    Page page;
    const auto waits = [&](uint32 label, uint32 blocker, StringView why) noexcept {
        StringBuilder<128> expected(page.system);
        expected.Append("  waits for the object it is attached to for 2.0 s: ");
        AppendObjectId(expected, rig.IdOf(blocker));
        CHECK(expected.Append(why).Append("\n").Status());
        return Describe(page, rig.client, rig.IdOf(label), {.nowNs = rig.nowNs})
            .Has(expected.View());
    };
    CHECK(waits(child, parent, " (not here)"));
    CHECK(page.Has("started no\n"));
    // 위의 것이 막혔으면 그것을 따라가 볼 수 있게 바로 위를 말한다.
    CHECK(waits(grandchild, child, " (not ready here)"));
    rig.Lose(lost);
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 0));
    CHECK(!Describe(page, rig.client, rig.IdOf(child)).Has("waits"));

    rig.client.host.spawnError = ErrorCode::Busy;
    const uint32 late = rig.Add(0, 1);
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 1 && rig.Apply(3500) == 1));
    Describe(page, rig.client, rig.IdOf(late), {.nowNs = rig.nowNs + 500 * MillisecondNs});
    CHECK(page.Has("  could not be created for 4.0 s\n"));
    CHECK(page.Has("created no, started no\n"));
    CHECK(page.Has("(not created yet)"));
    rig.client.host.spawnError = ErrorCode::None;
    CHECK(rig.Apply() == 0);

    // 옮길 메모리가 없다.
    rig.placeFails = true;
    rig.Move(late, 0, 9);
    CHECK((rig.Exchange() == ErrorCode::None && rig.Apply() == 1 && rig.Apply(1000) == 1));
    CHECK(Describe(page, rig.client, rig.IdOf(late), {.nowNs = rig.nowNs})
              .Has("  could not be moved to its received place for 1.0 s\n"));
    rig.placeFails = false;
    CHECK(rig.Apply() == 0);
}

// 더한 부분은 순번과 실제 타입을 말한다.
TEST(NetStateText_PartsNameTheirRealType) {
    ReplicationTypes types;
    PlaceRig rig(types);
    const uint32 owner = rig.Add();
    const uint32 piece = rig.AddPiece(owner, {.parent = owner, .value = 2}, true);
    rig.Settle();
    CHECK((rig.Apply() == 0 && rig.IsPieceStarted(piece)));
    Page page;
    for (const bool onServer : {true, false}) {
        if (onServer) {
            Describe(page, rig.server, rig.IdOf(owner));
        } else {
            Describe(page, rig.client, rig.IdOf(owner));
        }

        CHECK(page.Has("  part 0 ReplicatedWriter: "));
        CHECK(page.Has("ReplicatedLinksChild (added #1) as ReplicatedLinks: "));
    }

    rig.RemovePiece(piece);
    Describe(page, rig.server, rig.IdOf(owner));
    CHECK(!page.Has("ReplicatedLinksChild"));
}

// 두 쪽에 견줄 것이 든 상태다.
struct DumpRig {
    explicit DumpRig(ReplicationTypes& types, bool owned) noexcept : server(types), client(types) {
        connection = Connect(server);
        const uint32 owner = owned ? connection : 0;
        model = server.Make<ReplicatedModel>();
        ReplicatedModel& values = server.Get(model);
        values.health = 42;
        values.ammo = 7;
        values.team = 3;
        values.alertness = 0.25f;
        REQUIRE(values.title.TryAssign("Night \"Owl\"\n"));
        values.stance = ReplicatedStance::Stand;
        values.velocity = Vec3d(1.23456789, -2.0, 0.004);
        values.aim = Vec3(0.6f, 0.8f, 0.0f);
        for (const int32 score : {-3, 9, 0}) {
            REQUIRE(values.scores.TryPushBack(score));
        }

        values.marker = Vec3(4.0f, 5.0f, 6.0f);
        values.slots[1] = 200;
        values.lastHit.damage = 11;
        values.splitHit.damage = 12;
        ids[0] = Register(server, {.root = model.Handle(), .owner = owner, .controller = owner});

        inventory = server.Make<ReplicatedInventory>();
        for (const int32 item : {8, 6, 7}) {
            REQUIRE(server.Get(inventory).order.TryPushBack(item));
        }

        REQUIRE(server.Get(inventory).bytes.TryPushBack(uint8{250}));
        ids[1] = Register(server, {.root = inventory.Handle()});

        links = server.Make<ReplicatedReferences>();
        ReplicatedReferences& pointing = server.Get(links);
        pointing.target = WeakObjectRef<Object>(model.Handle());
        REQUIRE(pointing.members.TryPushBack(WeakObjectRef<Object>(inventory.Handle())));
        REQUIRE(pointing.members.TryPushBack(WeakObjectRef<Object>()));
        ids[2] = Register(server, {.root = links.Handle()});
    }

    void Settle() noexcept {
        server.Pass();
        for (uint32 round = 0; round < 3; ++round) {
            (void)Deliver(server, client, connection);
        }
    }

    void Write() noexcept {
        sent.text.Clear();
        received.text.Clear();
        CHECK(server.replication.DescribeState(connection, 77, sent.text));
        CHECK(client.replication.DescribeState(received.text));
    }

    ServerSide server;
    ClientSide client;
    uint32 connection = 0;
    RootRef<ReplicatedModel> model;
    RootRef<ReplicatedInventory> inventory;
    RootRef<ReplicatedReferences> links;
    NetObjectId ids[3];
    Page sent;
    Page received;
};

// 다 도착했으면 두 쪽의 글은 앞의 세 줄만 다르다.
TEST(NetStateText_BothSidesDumpTheSameState) {
    ReplicationTypes types;
    for (const bool owned : {false, true}) {
        DumpRig rig(types, owned);
        rig.Settle();
        CHECK(HasConverged(rig.server, rig.client, rig.connection, rig.ids));
        rig.Write();
        CHECK(rig.sent.Line(0) == StringView("server, connection 77"));
        CHECK(rig.sent.Line(1) == StringView("revision 1, server tick 1, 3 objects"));
        CHECK(rig.sent.Line(2) == StringView("not confirmed: none"));
        CHECK(rig.received.Line(0) == StringView("client"));
        CHECK(rig.received.Line(1) == rig.sent.Line(1));
        CHECK(rig.received.Line(2) == StringView("ending: none"));
        CHECK(rig.sent.Body() == rig.received.Body());
        // 한 번만 보내는 필드의 지금 값은 상대가 모른다. 보이지 않는 필드는 줄이 없다.
        CHECK(Has(rig.sent.Field("team"), " team = (initial only)"));
        CHECK(rig.sent.Field("alertness").IsEmpty());
        CHECK(rig.sent.Field("ammo").IsEmpty() == !owned);
        CHECK(rig.sent.Field("aim").IsEmpty() == owned);
        CHECK(rig.sent.Has("ReplicatedModel, owned, controlling\n") == owned);
        CHECK(Has(rig.sent.Field("health"), " health = 42"));

        // 한 필드가 달라지면 그 줄만 다르다. 도착하기 전의 객체는 서버의 글에 없다.
        Page before;
        CHECK(before.text.TryAppend(rig.received.text.View()));
        rig.server.Get(rig.model).health = 43;
        rig.server.Mark(rig.model.Handle(), "health");
        rig.server.Pass();
        rig.Write();
        StringBuilder<64> waiting(before.system);
        AppendObjectId(waiting.Append("not confirmed: "), rig.ids[0]);
        CHECK(rig.sent.Line(2) == waiting.View());
        CHECK(!rig.sent.Has("ReplicatedModel"));
        rig.Settle();
        rig.Write();
        CHECK(rig.sent.Body() == rig.received.Body());
        REQUIRE(rig.received.Lines() == before.Lines());
        usize different = 0;
        for (usize line = 3; line < before.Lines(); ++line) {
            if (!(rig.received.Line(line) == before.Line(line))) {
                ++different;
                CHECK(Has(rig.received.Line(line), " health = 43"));
            }
        }

        CHECK(different == 1);
        const auto unknown =
            rig.server.replication.DescribeState(rig.connection + 1, 0, rig.sent.text);
        CHECK((!unknown && unknown.Error() == ErrorCode::NotFound));
    }
}

// 이름 표가 다른 두 프로세스다. 받는 쪽에 대소문자만 다른 이름이 먼저 있어도 글이 같다.
TEST(NetStateText_NamesReadTheSameInTwoProcesses) {
    ReplicationTypes types;
    NamePool names(types.allocator);
    REQUIRE(names.Initialize());
    for (const StringView text : {"SWORD_12", "ZETA", "alpha", "Mid_3", "Unused"}) {
        REQUIRE(names.TryIntern(text));
    }

    ServerSide server(types);
    ClientSide client(types, {}, nullptr, &names);
    const uint32 connection = Connect(server);
    const auto intern = [&types](StringView text) noexcept {
        auto name = types.names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    };
    RootRef<ReplicatedReferences> roots[2];
    NetObjectId ids[2];
    const StringView titles[] = {"Sword_12", "sword_12"};
    for (usize index = 0; index < 2; ++index) {
        roots[index] = server.Make<ReplicatedReferences>();
        ReplicatedReferences& source = server.Get(roots[index]);
        source.title = intern(titles[index]);
        for (const StringView text : {"zeta", "Alpha", "mid_20", "mid_3"}) {
            REQUIRE(source.tags.Add(intern(text)));
            REQUIRE(source.history.TryPushBack(intern(text)));
        }

        ids[index] = Register(server, {.root = roots[index].Handle()});
    }

    server.Pass();
    (void)Deliver(server, client, connection);
    REQUIRE(client.Get<ReplicatedReferences>(ids[1]) != nullptr);
    Page sent;
    Page received;
    CHECK(server.replication.DescribeState(connection, connection, sent.text));
    CHECK(client.replication.DescribeState(received.text));
    CHECK((sent.Has(" title = 'Sword_12'\n") && sent.Has(" title = 'sword_12'\n")));
    CHECK((sent.Has("'mid_20'") && sent.Has("'Alpha'")));
    CHECK(sent.Body() == received.Body());
}

TEST(NetStateText_SchemasAreListedByName) {
    ReplicationTypes types;
    DumpRig rig(types, false);
    rig.Settle();
    Page server;
    Page client;
    CHECK(DescribeSchemas(types.table, rig.server.replication.Store(), server.text));
    CHECK(DescribeSchemas(types.table, rig.client.replication.Store(), client.text));
    CHECK(server.text.View() == client.text.View());
    CHECK(server.Lines() == types.table.Count() + 1);
    CHECK(server.LineWith(" ReplicatedModel: ").EndsWith(" bits, 1 objects"));
    CHECK(server.LineWith(" ReplicatedWriter: ").EndsWith(" bits, 0 objects"));
    CHECK(server.Line(types.table.Count()).StartsWith("17 classes, "));
    // 상한에는 NetDelta 필드의 단위 mask도 든다: pose가 4 bit, step이 2 bit다.
    const NetSchema& mover =
        types.table.At(types.table.Find(TypeIdOf<reflection_fixture::ReplicatedMover>()))->Schema();
    uint64 bits = 4 + 2;
    for (usize field = 0; field < mover.Fields().Size(); ++field) {
        bits += mover.FieldNode(field).maxBits;
    }

    CHECK(MostBits(mover) == bits);
    for (usize line = 1; line < types.table.Count(); ++line) {
        // 앞은 해시 여덟 자와 빈칸이다.
        const StringView above = server.Line(line - 1);
        const StringView below = server.Line(line);
        CHECK(StringView::CompareBytes(above.SliceBytes(9, above.ByteCount() - 9),
                                       below.SliceBytes(9, below.ByteCount() - 9)) < 0);
    }
}

// 글을 쓰다 메모리가 없으면 오류이고, 반만 쓴 것을 성공이라 하지 않는다.
TEST(NetStateText_FailsWithoutMemory) {
    ReplicationTypes types;
    DumpRig rig(types, true);
    rig.Settle();
    SystemAllocator system;
    NFailAllocator failing(system);
    ScopedNetAllocatorOverride scope(failing);
    for (uint32 kind = 0; kind < 5; ++kind) {
        const auto write = [&](StringBuilderBase& out) noexcept {
            switch (kind) {
            case 0:
                return rig.server.replication.DescribeObject(rig.ids[0], {}, rig.server.context,
                                                             out);
            case 1:
                return rig.client.replication.DescribeObject(rig.ids[0], {}, out);
            case 2:
                return rig.server.replication.DescribeState(rig.connection, 1, out);
            case 3:
                return rig.client.replication.DescribeState(out);
            default:
                return DescribeSchemas(types.table, rig.server.replication.Store(), out);
            }
        };
        StringBuilder<16> whole(system);
        REQUIRE(write(whole));
        uint64 attempt = 1;
        for (;; ++attempt) {
            REQUIRE(attempt < 10'000);
            StringBuilder<16> text(failing);
            failing.FailOnAttempt(attempt);
            const auto written = write(text);
            const bool reached = failing.Attempts() >= attempt;
            failing.DisableFailure();
            CHECK((written ? text.View() == whole.View()
                           : reached && written.Error() == ErrorCode::OutOfMemory));
            if (!reached) {
                break;
            }
        }

        CHECK(attempt > 2);
    }
}

} // namespace net_state_text_tests_file
} // namespace rocks::net::test
