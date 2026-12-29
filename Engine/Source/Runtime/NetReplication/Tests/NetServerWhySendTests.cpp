#include "NetLevelTestSupport.h"
#include "NetSendLineTestSupport.h"
#include "NetServerInterestTestSupport.h"
#include "NetServerWhyTestSupport.h"

#include <ReflectionTestFixtures/RpcFixture.generated.h>

// 범위에 든 객체를 왜 지금 보내지 않는지를 적는 글이다(Docs/Design/GameNetworking 7.31·7.32절).
// 까닭 하나마다 장면 하나다.
namespace rocks::net::test {
namespace net_server_why_send_tests_file {

using namespace reflection_fixture;
using server_interest::SpatialLevel;

void Mark(RpcEventBed& bed, const RpcEventBed::Object& object) noexcept {
    ++bed.Server(object).score;
    bed.server.Mark(object.root.Handle(), "score");
}

Array<uint8> Filled(Allocator& allocator, usize count) noexcept {
    Array<uint8> bytes(allocator);
    CHECK(bytes.TryResize(count));
    return bytes;
}

// 시작 하나가 가는 동안이다. 확인이 온 뒤에는 받는 쪽을 보라고 한다.
TEST(NetServerWhy_FirstStateIsFollowed) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    WhyReader why(types, bed.server.replication);
    const uint32 here = bed.Connection();
    bed.Pass();
    const auto object = bed.Add({.sync = false}); // 이 패스는 이미 상태를 읽었다
    CHECK(why.Says(object.id, here, "  record       Creating, sent 0, acked 0, "));
    CHECK(why.Says(object.id, here, "; waits for its first state\n"));
    bed.Pass();
    CHECK(why.Says(object.id, here, "  queue        Rest, waited 1 passes, sent every 1, score "));
    CHECK(!why.Why(object.id, here).Contains("first state"));
    TestPacket packet;
    bed.Write(packet);
    CHECK(why.Says(object.id, here,
                   "  queue        waits to hear whether its start or end arrived\n"));
    CHECK(why.Says(object.id, here, ", in flight 1\n"));
    CHECK(!why.Why(object.id, here).Contains("the client confirmed"));
    CHECK(bed.Read(packet) == ErrorCode::None);
    bed.Resolve(packet, true);
    CHECK(why.Says(object.id, here, "  queue        nothing to send\n"));
    StringBuilder<> hint(types.allocator);
    CHECK(hint.TryAppendFormat("  the client confirmed this state; if it does not show there, run "
                               "net.object {} on that client\n",
                               object.id.Index()));
    CHECK(why.Says(object.id, here, hint.View()));
    Mark(bed, object);
    bed.Pass();
    CHECK(why.Says(object.id, here, "  record       Present, "));
    CHECK(!why.Why(object.id, here).Contains("the client confirmed"));
}

// 멈춘 것은 다시 받을 때까지 보내지 않는다.
TEST(NetServerWhy_PausedObjectsAreNotSent) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    WhyReader why(types, bed.server.replication);
    const auto object = bed.Add({.keep = true});
    REQUIRE(bed.server.replication.SetFilter(object.id, NetObjectFilter::OwnerOnly, true));
    (void)bed.Sync();
    CHECK(why.Says(object.id, bed.Connection(), "  record       Paused, "));
    CHECK(why.Says(object.id, bed.Connection(),
                   "  queue        not sent while it is out of scope\n"));
}

// 결말을 모르는 채 역할이 되풀이해 바뀌면 옛 패킷의 결말을 기다린다.
TEST(NetServerWhy_OldPacketsAreWaitedFor) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    WhyReader why(types, bed.server.replication);
    const auto object = bed.Add();
    constexpr uint32 Turns = 40;
    Array<TestPacket> packets(types.allocator);
    REQUIRE(packets.TryResize(Turns));
    const uint32 here = bed.Connection();
    constexpr StringView Waits = "  queue        waits until its old packets are settled\n";
    CHECK(!why.Why(object.id, here).Contains(Waits));
    for (uint32 turn = 0; turn < Turns; ++turn) {
        REQUIRE(bed.server.replication.SetOwner(object.id, turn % 2 == 0 ? here : 0));
        bed.Write(packets[turn]);
    }

    CHECK(packets[Turns - 1].bytes == 0);
    CHECK(why.Says(object.id, here, Waits));
    for (const TestPacket& packet : packets) {
        if (packet.bytes != 0) {
            bed.Resolve(packet, true);
        }
    }

    CHECK(!why.Why(object.id, here).Contains(Waits));
}

// 큰 레코드가 자리를 기다리고, 가고, 보낼 수 없는 때다.
TEST(NetServerWhy_LargeRecordsAreFollowed) {
    ReplicationTypes types;
    ServerSide server(types);
    ClientSide client(types);
    WhyReader why(types, server.replication);
    auto added = server.replication.AddConnection(0);
    REQUIRE(added);
    const uint32 here = added.Value();
    RootRef<ReplicatedInventory> roots[2];
    NetObjectId ids[2];
    const auto grow = [&](usize at, int32 count) noexcept {
        for (int32 value = 0; value < count; ++value) {
            REQUIRE(server.Get(roots[at]).order.TryPushBack(value));
        }

        server.Mark(roots[at].Handle(), "order");
    };
    for (usize at = 0; at < 2; ++at) {
        roots[at] = server.Make<ReplicatedInventory>();
        auto made = server.replication.Register({.root = roots[at].Handle()}, server.context);
        REQUIRE(made);
        ids[at] = made.Value();
        grow(at, 400);
    }

    server.Pass();
    TestPacket packet;
    WritePacket(server, here, packet, NetMaxBodyBytes);
    CHECK(why.Says(ids[0], here,
                   "  queue        Large, waited 1 passes, sent every 1; goes as a "
                   "message after those in front of it\n"));
    TestMessages messages(types.allocator);
    messages.room.now = 100;
    CHECK(server.replication.SendLargeRecords(here, messages, server.context) == 0);
    CHECK(why.Says(ids[0], here, " bytes of room for messages\n"));
    CHECK(why.Says(ids[1], here, "; goes as a message after those in front of it\n"));
    messages.room.now = NetMaxReliableMessageBytes;
    CHECK(server.replication.SendLargeRecords(here, messages, server.context) != 0);
    CHECK(why.Says(ids[0], here, "  queue        waits until its large message is confirmed\n"));
    while (messages.DeliverNext(server, client, here)) {
    }

    (void)Deliver(server, client, here);
    CHECK(why.Says(ids[0], here, "  queue        nothing to send\n"));
    grow(0, 500);
    server.Pass();
    WritePacket(server, here, packet, NetMaxBodyBytes);
    messages.room = {.now = 1'000, .largest = 1'000};
    CHECK(server.replication.SendLargeRecords(here, messages, server.context) == 0);
    CHECK(why.Says(ids[0], here, "  queue        too large to send\n"));
}

// 부분이 많이 늘어난 구성이 확정될 때까지 큰 RPC가 들어갈 자리가 없다.
TEST(NetServerWhy_CallsWaitForTheStructure) {
    ReplicationTypes types;
    RpcEventBed bed(types);
    WhyReader why(types, bed.server.replication);
    const auto object = bed.Add();
    Array<RootRef<RpcEvents>> parts(types.allocator);
    for (usize at = 0; at < 60; ++at) {
        CHECK(parts.TryPushBack(bed.server.Make<RpcEvents>()));
        CHECK(
            bed.server.replication.AddSubobject(object.id, parts[at].Handle(), bed.server.context));
    }

    bed.Pass();
    TestPacket structure;
    bed.Write(structure, 0, LinePacketBytes);
    REQUIRE((structure.bytes != 0 && !structure.more));
    bed.Server(object).SendLoad(Filled(types.allocator, 1'000));
    CHECK(bed.last.drop == NetRpcDrop::None);
    constexpr StringView Waits =
        "  queue        its RPCs wait until its new components are confirmed\n";
    CHECK(why.Says(object.id, bed.Connection(), "  queue        Rest, "));
    TestPacket none;
    bed.Write(none, 0, LinePacketBytes);
    CHECK((none.bytes == 0 && why.Says(object.id, bed.Connection(), Waits)));
    CHECK(bed.Read(structure) == ErrorCode::None);
    bed.Resolve(structure, true);
    CHECK(!why.Why(object.id, bed.Connection()).Contains(Waits));
    bed.Drain(0, LinePacketBytes);
}

// 멀고 레벨도 열리지 않은 것은 둘 다 적는다. 가까이 가도 오지 않는다는 것을 알아야 한다.
TEST(NetServerWhy_ClosedLevelsAreToldOutOfScope) {
    ReplicationTypes types;
    SpatialLevel level(types);
    WhyReader why(types, level.rig.server.replication);
    const uint32 here = level.rig.connection;
    level.rig.Exchange(2);
    CHECK(why.Says(level.ids[0], here, "  => in scope: in range (its level is not open there: "));
    CHECK(why.Says(level.ids[3], here, "  => out of scope: its level is not open there: "));
    CHECK(why.Says(level.ids[3], here, "; too far: "));
    CHECK(why.Says(level.ids[3], 0, ": out of scope: its level is not open there: "));
    CHECK(WhyReader::Has(why.Scope(here), "  3 of them wait until their level is open there\n"));
    CHECK(WhyReader::Has(why.Scope(here), "  1 level not open there\n  1 too far\n"));

    // 끌어오는 것이 있으면 막는 것은 레벨뿐이다.
    const auto source = level.rig.server.Make<RpcEvents>();
    auto made =
        level.rig.server.replication.Register({.root = source.Handle()}, level.rig.server.context);
    REQUIRE(made);
    NetInterest& interest = level.rig.server.replication.Interest();
    REQUIRE(interest.TryAddDependency(made.Value().Index(), level.ids[3].Index()));
    level.rig.Exchange(2);
    CHECK(why.Says(level.ids[3], here, "  depends      ", made.Value(), " would bring it, but "));
    CHECK(why.Says(level.ids[3], here, "  => out of scope: its level is not open there: "));
    CHECK(!why.Why(level.ids[3], 0).Contains("too far"));
    (void)level.rig.Load(1);
    level.rig.Exchange();
    CHECK(why.Says(level.ids[3], here, "  => in scope: brought by ", made.Value(), "\n"));
}

// 레벨에 놓인 것은 번호의 확인을 먼저 기다린다.
TEST(NetServerWhy_NumbersAreWaitedFor) {
    ReplicationTypes types;
    LevelRig rig(types);
    WhyReader why(types, rig.server.replication);
    (void)rig.Open(1);
    const NetObjectId id = rig.IdOf(1, 0);
    rig.Exchange(1);
    CHECK(why.Says(id, rig.connection, "  level        not open there: "));
    CHECK(why.Says(id, rig.connection,
                   "  => in scope: every connection receives it (its level is not open there: "));
    CHECK(why.Says(id, rig.connection, "  record       None\n"));
    CHECK(WhyReader::Has(why.Scope(rig.connection), "  4 of them wait until their level is open "
                                                    "there\n"));
    const uint32 serial = rig.Load(1);
    rig.Report();
    while (rig.HearReport()) {
    }

    rig.Speak();
    REQUIRE(rig.RecordOf(id) == NetRecordState::Binding);
    CHECK(why.Says(id, rig.connection,
                   "  => in scope: every connection receives it (its number is on the way)\n"));
    CHECK(why.Says(id, rig.connection, "  queue        waits until its number is confirmed\n"));
    CHECK(WhyReader::Has(why.Scope(rig.connection), "  4 of them wait until their level is open "
                                                    "there\n"));
    rig.Exchange();
    CHECK(why.Says(id, rig.connection, "  level        ok (open there)\n"));
    CHECK(why.Says(id, rig.connection, "  => in scope: every connection receives it\n"));
    CHECK(why.Says(id, rig.connection, "  queue        nothing to send\n"));
    CHECK(!why.Scope(rig.connection).Contains("wait until their level"));

    // 복제를 멈춘 구성원은 번호만 남는다.
    rig.server.replication.StopReplication(id, rig.server.context);
    rig.Exchange();
    if (rig.server.replication.IdAt(id.Index()) == id) {
        CHECK(why.Says(id, 0, "  not replicated; its level keeps the number\n"));
    }

    CHECK(serial != 0);
}

// 저장된 그대로라 상태가 가지 않은 객체의 첫 RPC는 다음 패스가 상태를 담은 뒤에 함께 간다.
TEST(NetServerWhy_UntouchedCallsWaitForTheState) {
    ReplicationTypes types;
    LevelRig rig(types);
    WhyReader why(types, rig.server.replication);
    NetServerReplication& server = rig.server.replication;
    server.Rpcs().Configure({}, &rig.server.stats);
    const RootRef<RpcEvents> root = rig.server.Make<RpcEvents>();
    auto level = server.Levels().TryAdd(
        {.key = Guid{7, 7}, .name = "Voices", .memberCount = 1, .rosterHash = 5});
    REQUIRE(level);
    REQUIRE(
        server.Levels().Register(level.Value(), 0, {.root = root.Handle()}, rig.server.context));
    const NetObjectId id = server.Levels().MemberId(level.Value(), 0);
    server.SetFirstTouch(id, NetTouch::None);
    REQUIRE(server.Levels().Publish(level.Value()));
    const TypeId parts[] = {TypeIdOf<RpcEvents>()};
    const NetClientLevelMember members[] = {{.parts = parts}};
    auto serial = rig.client.replication.Levels().TryAdd(
        {.key = Guid{7, 7}, .name = "Voices", .rosterHash = 5, .members = members});
    REQUIRE(serial);
    CHECK(!rig.client.host
               .MakePlaced({.level = serial.Value(), .member = 0, .entity = Guid{7, 8}}, parts)
               .IsNull());
    rig.Exchange();
    REQUIRE((rig.RecordOf(id) == NetRecordState::Present && server.UntouchedCount() == 1));
    CHECK(why.Says(id, rig.connection, "  queue        nothing to send\n"));
    const NetObjectPart* part = server.PartOf(server.FindReference(root.Handle()));
    REQUIRE(part != nullptr);
    const Span<const NetRpcSchema> rpcs = server.Table().At(part->schema)->Rpcs();
    uint32 number = 0;
    while (rpcs[number].FullName() != StringView("RpcEvents::Tell")) {
        ++number;
    }

    const int32 value = 7;
    const void* const arguments[] = {&value};
    CHECK(server.Rpcs().Submit(root.Handle(), number, arguments, 0).drop == NetRpcDrop::None);
    CHECK(why.Says(id, rig.connection, "  queue        its RPCs wait for its first state\n"));
    rig.Exchange();
    CHECK(why.Says(id, rig.connection, "  queue        nothing to send\n"));
    const RpcEvents* mine = rig.client.Get<RpcEvents>(id);
    REQUIRE(mine != nullptr);
    CHECK((mine->log.Size() == 1 && mine->log[0] == 7));
}

// 간격을 둔 것의 다음 차례가 정말 그 패스다. 묶음에 든 것은 뿌리의 차례에 함께 간다.
void CheckNextTurn(ReplicationTypes& types, bool isMember) noexcept {
    server_interest::InterestBed scene(types, 1);
    RpcEventBed& bed = scene.bed;
    WhyReader why(types, bed.server.replication);
    constexpr uint32 Interval = 6;
    const auto root = scene.Spawn(0.0);
    const auto object = isMember ? scene.Spawn(0.0) : bed.Add();
    if (isMember) {
        scene.Place(object.id, 0.0, root.id);
    }

    scene.Sync(2);
    REQUIRE(bed.server.replication.SetSchedule(object.id, {.minInterval = Interval}));
    uint32 longest = 0;
    for (uint32 round = 0; round < 20; ++round) {
        Mark(bed, object);
        if (bed.Sync() != 0) {
            continue;
        }

        const StringView text = why.Why(object.id, bed.Connection());
        CHECK(WhyReader::Has(text, "sent every 6, next in "));
        uint32 left = 0;
        for (uint32 passes = 1; passes <= Interval; ++passes) {
            StringBuilder<> expected(types.allocator);
            CHECK(expected.TryAppendFormat(", next in {}, score ", passes));
            left = text.Contains(expected.View()) ? passes : left;
        }

        CHECK(left != 0);
        longest = left > longest ? left : longest;
        for (uint32 pass = 1; pass < left; ++pass) {
            CHECK(bed.Sync() == 0);
        }

        CHECK(bed.Sync() == 1);
        for (uint32 skip = 0; skip < round % 4; ++skip) {
            (void)bed.Sync();
        }
    }

    CHECK(longest >= 3);
    // 차례가 왔는데 나가지 못했으면 나갈 때까지 다음 패스가 차례다.
    Mark(bed, object);
    for (uint32 pass = 0; pass < 2 * Interval; ++pass) {
        bed.Pass();
    }

    CHECK(why.Says(object.id, bed.Connection(), ", next in 1, score "));
    CHECK(bed.Sync() == 1);
}

TEST(NetServerWhy_NextTurnIsTold) {
    ReplicationTypes types;
    CheckNextTurn(types, false);
    CheckNextTurn(types, true);
}

// 들어가지 않아 미룬 것과, 패킷이 나가지 못하는 연결이다.
TEST(NetServerWhy_FullLinesAreTold) {
    ReplicationTypes types;
    SendLine line(types);
    WhyReader why(types, line.Server());
    const uint32 here = line.bed.Connection();
    for (uint32 number = 0; number < 3; ++number) {
        (void)line.Add({.bytes = 700});
    }

    line.Settle();
    uint32 deferred = 0;
    for (uint32 pass = 0; pass < 10; ++pass) {
        for (usize at = 0; at < line.Count(); ++at) {
            line.Touch(at);
        }

        line.Step();
        for (usize at = 0; at < line.Count(); ++at) {
            deferred += why.Why(line.At(at).id, here)
                                .Contains("; it did not fit in a packet and goes first in a "
                                          "later one\n")
                            ? 1
                            : 0;
        }
    }

    CHECK(deferred >= 5);
    CHECK(why.Says(line.At(0).id, here, "  connection   ordered its updates 0 passes ago: "));
    CHECK(!why.Why(line.At(0).id, here).Contains("nothing could go since"));
    for (uint32 pass = 0; pass < 4; ++pass) {
        line.bed.Pass();
    }

    CHECK(why.Says(line.At(0).id, here, "ordered its updates 4 passes ago: "));
    CHECK(why.Says(line.At(0).id, here, "; nothing could go since, look at net.conn\n"));
    CHECK(WhyReader::Has(why.Scope(here), "waiting longest to be sent:\n  #"));
}

} // namespace net_server_why_send_tests_file
} // namespace rocks::net::test
