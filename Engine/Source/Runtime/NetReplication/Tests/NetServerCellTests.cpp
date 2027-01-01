#include "NetServerInterestTestSupport.h"
#include "NetServerWhyTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/NFailAllocator.h>
#include <stdio.h>

// 셀을 올린 연결에만 보내는 객체다(Docs/Design/GameNetworking 7.20·7.29절). 자리에서 셀을 찾는
// 일은 시험의 표가 대신한다.
namespace rocks::net::test {
namespace net_server_cell_tests_file {

using namespace reflection_fixture;
using rocks::test::NFailAllocator;
using server_interest::Away;
using server_interest::Range;

constexpr uint32 MaxClients = 3;
constexpr uint64 MaxKey = 4;

// 레벨 key가 [min, max]의 바닥이다. 겹칠 수 있다.
struct Floor {
    double min = 0.0;
    double max = 0.0;
};

class CellBed {
public:
    explicit CellBed(ReplicationTypes& types_, uint32 clientCount = 1,
                     const NetServerReplicationDesc& desc = {.maxObjects = 256}) noexcept
        : types(types_), clients(clientCount), objects(types_.allocator) {
        for (uint32 at = 0; at < clients; ++at) {
            auto made = UniquePtr<LevelRig>::TryMake(types.allocator, types, desc);
            REQUIRE(made);
            rigs[at] = Move(made.Value());
            connections[at] = rigs[0]->connection;
            if (at != 0) {
                Connect(at);
            }

            View(at, 0.0);
        }

        Server().Rpcs().Configure({}, &rigs[0]->server.stats);
        floors[1] = {.min = 0.0, .max = 100.0};
        floors[2] = {.min = 50.0, .max = 200.0};
        floors[3] = {.min = 300.0, .max = 400.0};
        floors[4] = {.min = 300.0, .max = 400.0};
    }

    NetServerReplication& Server() noexcept {
        return rigs[0]->server.replication;
    }

    NetInterest& Interest() noexcept {
        return Server().Interest();
    }

    void Connect(uint32 at) noexcept {
        auto added = Server().AddConnection(0);
        REQUIRE(added);
        connections[at] = added.Value();
    }

    void View(uint32 at, double x) noexcept {
        const Vec3d views[] = {{x, 0.0, 0.0}};
        Interest().SetViews(connections[at], views);
    }

    NetObjectId Spawn(double x, bool needsCell = true) noexcept {
        CHECK(objects.TryPushBack(rigs[0]->server.Make<RpcEvents>()));
        auto made =
            Server().Register({.root = objects.Last().Handle(), .filter = NetObjectFilter::Spatial},
                              rigs[0]->server.context);
        CHECK(made);
        const NetObjectId id = made ? made.Value() : NetObjectId{};
        Interest().SetRange(id.Index(), Range, true);
        Interest().SetRoot(id.Index(), id.Index());
        Interest().SetRequiresCell(id.Index(), needsCell);
        MoveTo(id, x);
        return id;
    }

    void MoveTo(NetObjectId id, double x) noexcept {
        CHECK(Interest().SetPlace(id.Index(), {x, 0.0, 0.0}, false));
    }

    // 부르는 쪽(NetGame)이 자리마다 레벨을 찾는 일이다.
    void Find() noexcept {
        Server().VisitStaleCells([&](uint32 root) noexcept {
            ++searches;
            if (canFind) {
                CHECK(SetCellsOf(root));
            }
        });
    }

    Result<void> SetCellsOf(uint32 root) noexcept {
        NetServerLevelId found[MaxKey];
        uint32 count = 0;
        const double x = Interest().PlaceOf(root).x;
        for (uint64 key = 1; key <= MaxKey; ++key) {
            const NetServerLevelId id = Server().Levels().Find(LevelRig::KeyOf(key));
            if (!id.IsNull() && floors[key].min <= x && x <= floors[key].max) {
                found[count++] = id;
            }
        }

        return Server().SetCells(root, Span<const NetServerLevelId>(found, count));
    }

    // 보고를 듣고, 판정하고, 보낸다.
    void Pass(uint32 count = 1) noexcept {
        for (; count != 0; --count) {
            for (uint32 at = 0; at < clients; ++at) {
                Hear(at);
            }

            Find();
            rigs[0]->server.Pass();
            Server().Rpcs().BeginPass(static_cast<uint64>(rigs[0]->server.nowMs * 1.0e6));
            for (uint32 at = 0; at < clients; ++at) {
                Send(at);
            }
        }
    }

    void Hear(uint32 at) noexcept {
        LevelRig& rig = *rigs[at];
        rig.Report();
        while (rig.up.Count() != 0) {
            CHECK(Server().Levels().ReadReport(connections[at], rig.up.Front(),
                                               &rigs[0]->server.stats) ==
                  NetFrameOutcome::Accepted);
            rig.up.Pop();
        }
    }

    void Send(uint32 at) noexcept {
        ServerSide& server = rigs[0]->server;
        LevelRig& rig = *rigs[at];
        Server().Levels().SendMessages(connections[at], rig.down, &server.stats);
        (void)Server().SendLargeRecords(connections[at], rig.down, server.context);
        while (rig.down.DeliverNext(server, rig.client, connections[at])) {
        }

        CHECK(rig.down.Count() == 0);
        TestPacket packet;
        do {
            WritePacket(server, connections[at], packet);
            if (packet.bytes != 0) {
                CHECK(ReadPacket(rig.client, packet.Body()) == ErrorCode::None);
                Resolve(server, connections[at], packet, true);
            }
        } while (packet.bytes != 0 && packet.more);
        (void)rig.client.replication.ApplyPending(rig.client.context, 0);
    }

    ServerLevel& Open(uint64 key, bool publish = true) noexcept {
        return rigs[0]->Open(key, {.members = 1, .publish = publish});
    }

    void Shut(uint64 key) noexcept {
        rigs[0]->Shut(key);
    }

    uint32 Load(uint64 key, uint32 at = 0) noexcept {
        serials[at][key] = rigs[at]->Load(key, {.members = 1});
        return serials[at][key];
    }

    void Unload(uint64 key, uint32 at = 0) noexcept {
        rigs[at]->Unload(serials[at][key]);
        serials[at][key] = 0;
    }

    void Reload(uint64 key, uint32 at = 0) noexcept {
        Unload(key, at);
        (void)Load(key, at);
    }

    bool Has(NetObjectId id, uint32 at = 0) noexcept {
        const NetRecordState state = Server().RecordState(connections[at], id);
        return state == NetRecordState::Creating || state == NetRecordState::Present;
    }

    uint32 Spawned(uint32 at = 0) noexcept {
        return rigs[at]->client.host.spawned;
    }

    void Tell(uint32 object, int32 value) noexcept {
        const ObjectHandle handle = objects[object].Handle();
        const NetObjectPart* part = Server().PartOf(Server().FindReference(handle));
        REQUIRE(part != nullptr);
        const Span<const NetRpcSchema> rpcs = Server().Table().At(part->schema)->Rpcs();
        uint32 number = 0;
        while (rpcs[number].FullName() != StringView("RpcEvents::Tell")) {
            ++number;
        }

        const void* const arguments[] = {&value};
        CHECK(Server().Rpcs().Submit(handle, number, arguments, 0).drop == NetRpcDrop::None);
    }

    // 받는 쪽이 이 값들만 이 차례로 들었는지다.
    template <usize Count>
    bool Heard(NetObjectId id, const int32 (&values)[Count], uint32 at = 0) noexcept {
        const RpcEvents* mine = rigs[at]->client.Get<RpcEvents>(id);
        if (mine == nullptr || mine->log.Size() != Count) {
            return false;
        }

        usize number = 0;
        for (const int32 value : values) {
            if (mine->log[number++] != value) {
                return false;
            }
        }

        return true;
    }

    // 새로 올린 셀이라고 기다려 주지 않는다.
    void StopWaiting() noexcept {
        Interest().SetSettings({.cellWaitMs = 0});
    }

    // 전체 판정이 드물어, 바로 판정하지 않은 것이 드러나게 한다.
    void SetTick(double ms) noexcept {
        rigs[0]->server.tickMs = ms;
    }

    ReplicationTypes& types;
    uint32 clients = 0;
    UniquePtr<LevelRig> rigs[MaxClients];
    uint32 connections[MaxClients] = {};
    uint32 serials[MaxClients][MaxKey + 1] = {};
    Floor floors[MaxKey + 1];
    Array<RootRef<RpcEvents>> objects;
    bool canFind = true;
    uint32 searches = 0;
};

TEST(NetServerCell_OnlyConnectionsWithTheCellReceive) {
    ReplicationTypes types;
    CellBed bed(types, 2);
    (void)bed.Open(1);
    (void)bed.Load(1, 0);
    bed.Pass();
    const NetObjectId inside = bed.Spawn(10.0);
    const NetObjectId outside = bed.Spawn(250.0);
    const NetObjectId careless = bed.Spawn(10.0, false);
    bed.Pass(2);
    CHECK((bed.Has(inside, 0) && !bed.Has(inside, 1)));
    CHECK((bed.Has(outside, 0) && bed.Has(outside, 1)));
    CHECK((bed.Has(careless, 0) && bed.Has(careless, 1)));

    // 전체 판정의 차례가 아니어도 보고한 패스에 온다. 나갈 때는 지연도 없다.
    bed.SetTick(1.0);
    const NetScopeHistory* history = bed.Server().ScopeHistoryOf(bed.connections[1]);
    REQUIRE((history != nullptr && history->Count() == 0));
    (void)bed.Load(1, 1);
    bed.Pass();
    CHECK(bed.Has(inside, 1));
    CHECK((history->Count() == 1 && history->At(0).entered &&
           history->At(0).cause == NetScopeCause::Judged));
    bed.Unload(1, 1);
    bed.Pass();
    CHECK((history->Count() == 2 && !history->At(0).entered && history->At(0).object == inside &&
           history->At(0).cause == NetScopeCause::Cells));
    CHECK((!bed.Has(inside, 1) && bed.Has(outside, 1) && bed.Has(careless, 1)));
    CHECK((bed.Has(inside, 0) && bed.Spawned(0) == 3));
}

// 셀이 없어도 셀 때문이 아니면 그렇게 적지 않는다: 고정해서 든 것과, 이제 셀을 요구하지 않는 것이
// 멀어져 난 것이다.
TEST(NetServerCell_OnlyMissingCellsAreTheCause) {
    ReplicationTypes types;
    CellBed bed(types);
    bed.StopWaiting();
    (void)bed.Open(1);
    const NetObjectId pinned = bed.Spawn(10.0);
    const NetObjectId careless = bed.Spawn(10.0);
    bed.Pass(2);
    CHECK((!bed.Has(pinned) && !bed.Has(careless)));
    const NetScopeHistory* history = bed.Server().ScopeHistoryOf(bed.connections[0]);
    REQUIRE((history != nullptr && history->Count() == 0));
    const uint32 pins[] = {pinned.Index()};
    bed.Interest().SetPins(bed.connections[0], pins);
    bed.Interest().SetRequiresCell(careless.Index(), false);
    bed.Pass();
    CHECK((bed.Has(pinned) && bed.Has(careless) && history->Count() == 2));
    CHECK((history->At(0).entered && history->At(0).cause == NetScopeCause::Judged));
    CHECK((history->At(1).entered && history->At(1).cause == NetScopeCause::Judged));
    bed.MoveTo(careless, Away);
    bed.Pass(4);
    CHECK((!bed.Has(careless) && history->Count() == 3 && !history->At(0).entered &&
           history->At(0).cause == NetScopeCause::Judged));
}

// 내용이 겹친 셀은 모두 있어야 한다. 자리를 옮기면 그 자리의 셀을 본다.
TEST(NetServerCell_EveryCellUnderThePlaceCounts) {
    ReplicationTypes types;
    CellBed bed(types);
    bed.StopWaiting();
    (void)bed.Open(1);
    (void)bed.Open(2);
    (void)bed.Load(1);
    bed.Pass();
    const NetObjectId both = bed.Spawn(75.0);
    const NetObjectId first = bed.Spawn(10.0);
    bed.Pass();
    CHECK((!bed.Has(both) && bed.Has(first)));
    bed.MoveTo(both, 20.0);
    bed.MoveTo(first, 150.0);
    bed.Pass();
    CHECK((bed.Has(both) && !bed.Has(first)));
    (void)bed.Load(2);
    bed.Pass();
    CHECK((bed.Has(both) && bed.Has(first)));
}

// 바뀐 것이 없으면 다시 찾지 않는다. 자리, 레벨, 새 뿌리마다 한 번이다.
TEST(NetServerCell_CellsAreFoundOncePerChange) {
    ReplicationTypes types;
    CellBed bed(types);
    const NetObjectId id = bed.Spawn(10.0);
    const NetObjectId other = bed.Spawn(20.0);
    bed.Pass(3);
    CHECK(bed.searches == 2);
    bed.MoveTo(id, 11.0);
    bed.Pass(2);
    CHECK(bed.searches == 3);
    (void)bed.Open(1);
    bed.Pass(2);
    CHECK(bed.searches == 5);
    bed.Shut(1);
    bed.Pass(2);
    CHECK(bed.searches == 7);
    bed.Interest().SetRoot(other.Index(), id.Index()); // 구성원의 셀은 보지 않는다
    bed.MoveTo(other, 30.0);
    bed.Pass();
    CHECK(bed.searches == 7);
    bed.Interest().SetRoot(other.Index(), other.Index());
    bed.Pass();
    CHECK(bed.searches == 8);
    bed.Interest().SetRequiresCell(id.Index(), false);
    bed.MoveTo(id, 12.0);
    bed.Pass();
    CHECK(bed.searches == 8);
}

// 서버가 셀을 먼저 올렸다고 옆의 것이 사라지지 않는다. 새로 오는 것은 기다린다.
TEST(NetServerCell_NewCellsDoNotHideTheNear) {
    ReplicationTypes types;
    CellBed bed(types, 2);
    bed.Interest().SetSettings({.cellWaitMs = 1'000});
    const NetObjectId old = bed.Spawn(10.0);
    bed.Pass();
    (void)bed.Open(1);
    const NetObjectId fresh = bed.Spawn(10.0);
    bed.Pass(9);
    CHECK((bed.Has(old, 0) && bed.Has(old, 1) && !bed.Has(fresh, 0) && !bed.Has(fresh, 1)));
    (void)bed.Load(1, 0);
    bed.Pass();
    CHECK((bed.Has(old, 0) && bed.Has(fresh, 0) && bed.Has(old, 1) && !bed.Has(fresh, 1)));

    // 올리지 못한 연결에서는 시간이 지난 패스에 바로 나간다.
    bed.Pass();
    CHECK((bed.Has(old, 0) && bed.Has(fresh, 0) && !bed.Has(old, 1)));
    // 올렸던 것을 내리면 기다려 주지 않는다.
    bed.Unload(1, 0);
    bed.Pass();
    CHECK((!bed.Has(old, 0) && !bed.Has(fresh, 0) && bed.Spawned(1) == 1));
}

// 기다려 준 뒤에 올렸다가 내려도 시간이 남았다고 붙들지 않는다.
TEST(NetServerCell_LoadingEndsTheWait) {
    ReplicationTypes types;
    CellBed bed(types);
    const NetObjectId id = bed.Spawn(10.0);
    bed.Pass();
    (void)bed.Open(1);
    bed.Pass();
    (void)bed.Load(1);
    bed.Pass();
    CHECK(bed.Has(id));
    bed.Unload(1);
    bed.Pass();
    CHECK(!bed.Has(id));
}

// 서버가 멈춘 동안에는 보고를 읽지 못했다. 그 시간은 기다린 것이 아니다.
TEST(NetServerCell_StallsDoNotEndTheWait) {
    ReplicationTypes types;
    CellBed bed(types);
    bed.Interest().SetSettings({.cellWaitMs = 1'000});
    const NetObjectId id = bed.Spawn(10.0);
    bed.SetTick(100.0);
    bed.Pass();
    (void)bed.Open(1);
    bed.Pass(5);
    bed.SetTick(30'000.0);
    bed.Pass();
    CHECK(bed.Has(id));
    // 400 ms와 멈춤의 250 ms를 썼다.
    bed.SetTick(100.0);
    bed.Pass(3);
    CHECK(bed.Has(id));
    bed.Pass();
    CHECK(!bed.Has(id));
}

// 레벨마다 켠 때가 다르다. 시한이 지난 연결은 전체 판정의 차례가 아니어도 판정한다.
TEST(NetServerCell_WaitsEndOneByOne) {
    ReplicationTypes types;
    CellBed bed(types);
    bed.Interest().SetSettings({.cellWaitMs = 100});
    const NetObjectId first = bed.Spawn(10.0);
    const NetObjectId second = bed.Spawn(150.0);
    bed.Pass();
    bed.SetTick(1.0);
    (void)bed.Open(1);
    bed.Pass(40);
    (void)bed.Open(2);
    bed.Pass(60);
    CHECK((bed.Has(first) && bed.Has(second)));
    bed.Pass();
    CHECK((!bed.Has(first) && bed.Has(second)));
    bed.Pass(39);
    CHECK(bed.Has(second));
    bed.Pass();
    CHECK((!bed.Has(second) && bed.Interest().Counts().full == 1));
}

// 셀을 요구하는 것이 없거나 서버에 없는 레벨이면 보고가 와도 전체 판정을 하지 않는다.
TEST(NetServerCell_OtherReportsCostNothing) {
    ReplicationTypes types;
    CellBed bed(types);
    const NetObjectId plain = bed.Spawn(10.0, false);
    bed.Pass();
    bed.SetTick(1.0);
    bed.Pass();
    const auto judges = [&]() noexcept {
        bed.Pass();
        return bed.Interest().Counts().full != 0;
    };
    (void)bed.Open(1);
    CHECK(!judges());
    (void)bed.Load(1);
    CHECK(!judges());
    bed.Unload(1);
    CHECK(!judges());
    bed.Interest().SetRequiresCell(plain.Index(), true);
    CHECK(!judges());
    (void)bed.Load(2); // 서버가 올리지 않았다
    CHECK(!judges());
    bed.Unload(2);
    CHECK(!judges());
    ServerLevel& hidden = bed.Open(2, false); // 올렸지만 아직 내보내지 않았다
    CHECK(!judges());
    (void)bed.Load(2);
    CHECK(!judges());
    bed.Unload(2);
    CHECK(!judges());
    CHECK(bed.Server().Levels().Publish(hidden.id));
    CHECK(!judges());
    (void)bed.Open(3, false);
    bed.Shut(3); // 내보낸 적이 없다
    CHECK(!judges());
    (void)bed.Load(1);
    CHECK(judges());
    bed.Unload(1);
    CHECK(judges());
    bed.Shut(1);
    CHECK(judges());
    CHECK(!judges());
}

TEST(NetServerCell_NoWaitHidesAtOnce) {
    ReplicationTypes types;
    CellBed bed(types);
    bed.Interest().SetSettings({.cellWaitMs = 0});
    const NetObjectId id = bed.Spawn(10.0);
    bed.Pass();
    REQUIRE(bed.Has(id));
    bed.SetTick(1.0);
    (void)bed.Open(1);
    bed.Pass();
    CHECK(!bed.Has(id));
}

// 뒤에 접속한 연결에는 기다려 줄 까닭이 없다. 첫 판정 뒤에 온 보고도 그 패스에 반영한다.
TEST(NetServerCell_LateConnectionsStartWithoutTheNear) {
    ReplicationTypes types;
    CellBed bed(types, 2);
    const NetObjectId id = bed.Spawn(10.0);
    bed.Pass();
    (void)bed.Open(1);
    bed.Pass();
    bed.Server().RemoveConnection(bed.connections[1]);
    bed.Connect(1); // 기다리던 연결의 번호를 다시 쓴다
    bed.View(1, 0.0);
    bed.SetTick(1.0);
    bed.Pass(3);
    CHECK((bed.Has(id, 0) && !bed.Has(id, 1)));
}

TEST(NetServerCell_FirstReportOpensTheNear) {
    ReplicationTypes types;
    CellBed bed(types);
    bed.SetTick(1.0);
    (void)bed.Open(1);
    const NetObjectId id = bed.Spawn(10.0);
    bed.Pass(3);
    CHECK((!bed.Has(id) && bed.Interest().HasJudged(bed.connections[0])));
    (void)bed.Load(1);
    bed.Pass();
    CHECK((bed.Has(id) && bed.Server().Levels().IsReady(bed.connections[0])));
}

// 서버가 내린 셀은 세지 않는다. 한 프레임에 내렸다 올려도 가깝던 것은 끊기지 않는다.
TEST(NetServerCell_ReopenedCellsAreWaitedFor) {
    ReplicationTypes types;
    CellBed bed(types, 2);
    (void)bed.Open(1);
    (void)bed.Load(1, 0);
    const NetObjectId id = bed.Spawn(10.0);
    bed.Pass(2);
    CHECK((bed.Has(id, 0) && !bed.Has(id, 1)));
    bed.SetTick(1.0);
    bed.Shut(1);
    (void)bed.Open(1);
    const NetObjectId fresh = bed.Spawn(10.0);
    bed.Pass(100);
    CHECK((bed.Has(id, 0) && !bed.Has(fresh, 0) && !bed.Has(id, 1)));
    // 앞의 것을 내렸다는 보고가 기다림을 끝내지 않는다.
    bed.Unload(1, 0);
    bed.Pass(100);
    CHECK((bed.Has(id, 0) && !bed.Has(fresh, 0)));
    (void)bed.Load(1, 0);
    bed.Pass();
    CHECK((bed.Has(id, 0) && bed.Has(fresh, 0) && bed.Spawned(0) == 2));

    bed.Shut(1);
    bed.Pass();
    CHECK((bed.Has(id, 1) && bed.Has(fresh, 1)));
}

// 층을 끄고 한 패스 뒤에 켠다. 받는 쪽이 내렸다는 보고가 그 앞에 오든 뒤에 오든 끊기지 않는다.
TEST(NetServerCell_SwitchedCellsKeepTheNear) {
    for (uint32 round = 0; round < 2; ++round) {
        const bool isEarly = round == 0;
        ReplicationTypes types;
        CellBed bed(types);
        (void)bed.Open(1);
        (void)bed.Load(1);
        const NetObjectId id = bed.Spawn(10.0);
        bed.Pass(2);
        bed.Tell(0, 1);
        bed.Shut(1);
        if (isEarly) {
            bed.Unload(1);
        }

        bed.Pass();
        CHECK(bed.Has(id));
        bed.Tell(0, 2);
        (void)bed.Open(1);
        bed.Pass(3);
        CHECK(bed.Has(id));
        if (!isEarly) {
            bed.Unload(1);
            bed.Pass(3);
            CHECK(bed.Has(id));
        }

        bed.Tell(0, 3);
        (void)bed.Load(1);
        bed.Pass(3);
        CHECK((bed.Has(id) && bed.Spawned() == 1 && bed.Heard(id, {1, 2, 3})));
        bed.Unload(1);
        bed.Pass();
        CHECK(!bed.Has(id)); // 기다림은 끝났다
    }
}

// 기다리는 동안 붙이고 떼고, 기다려 주는 다른 셀로 건너가도 끊기지 않는다. 새로 오는 것은 혼자서는
// 들지 못한다.
TEST(NetServerCell_WaitingGroupsStayWhole) {
    ReplicationTypes types;
    CellBed bed(types);
    const NetObjectId car = bed.Spawn(10.0);
    const NetObjectId rider = bed.Spawn(20.0);
    bed.Pass(2);
    CHECK((bed.Has(car) && bed.Has(rider)));
    (void)bed.Open(1);
    (void)bed.Open(2);
    bed.Pass();
    bed.Tell(0, 1);
    bed.Tell(1, 5);
    bed.Interest().SetRoot(rider.Index(), car.Index());
    bed.Pass(3);
    CHECK((bed.Has(car) && bed.Has(rider)));
    bed.MoveTo(car, 150.0);
    bed.Pass(3);
    CHECK((bed.Has(car) && bed.Has(rider)));
    bed.Tell(0, 2);
    bed.Tell(1, 6);
    bed.Interest().SetRoot(rider.Index(), rider.Index());
    bed.MoveTo(rider, 70.0);
    bed.Pass(3);
    CHECK((bed.Has(car) && bed.Has(rider)));
    const NetObjectId fresh = bed.Spawn(70.0);
    bed.Pass(3);
    CHECK((bed.Has(car) && bed.Has(rider) && !bed.Has(fresh)));
    CHECK((bed.Heard(car, {1, 2}) && bed.Heard(rider, {5, 6}) && bed.Spawned() == 2));
    bed.StopWaiting();
    bed.Pass();
    CHECK((!bed.Has(car) && !bed.Has(rider)));
}

// 거리는 그룹과 무관하게 본다. 막혀 있어도 가깝던 것이므로, 기다리는 동안 문이 열리면 온다.
TEST(NetServerCell_OpenedGatesShareTheWait) {
    ReplicationTypes types;
    CellBed bed(types);
    auto group = bed.Server().AddGroup("Hidden");
    REQUIRE(group);
    const NetObjectId id = bed.Spawn(10.0);
    REQUIRE(bed.Server().SetObjectGroup(id, group.Value()));
    bed.Pass(2);
    CHECK((!bed.Has(id) && bed.Interest().IsNear(bed.connections[0], id.Index())));
    (void)bed.Open(1);
    bed.Pass(2);
    REQUIRE(bed.Server().SetGroupMember(group.Value(), bed.connections[0], true));
    bed.Pass();
    CHECK(bed.Has(id));
    bed.StopWaiting();
    bed.Pass();
    CHECK(!bed.Has(id));
}

// 뺀 레벨의 번호를 다른 레벨이 다시 써도 앞의 목록이 그것을 가리키지 않는다.
TEST(NetServerCell_ReusedLevelNumbersAreOthers) {
    ReplicationTypes types;
    CellBed bed(types);
    const uint32 before = bed.Open(1).id.number;
    const NetObjectId id = bed.Spawn(10.0);
    bed.Pass();
    CHECK(!bed.Has(id));
    bed.canFind = false; // 앞의 목록이 남는다
    bed.Shut(1);
    CHECK(bed.Open(3).id.number == before);
    bed.Pass();
    CHECK(bed.Has(id));

    // 앞의 것을 기다리던 표시도 남지 않는다.
    bed.Shut(3);
    const NetServerLevelId hidden = bed.Open(4, false).id;
    CHECK(hidden.number == before);
    bed.canFind = true;
    bed.MoveTo(id, 350.0);
    bed.Pass();
    CHECK(bed.Has(id));
    REQUIRE(bed.Server().Levels().Publish(hidden));
    bed.Pass();
    CHECK(bed.Has(id));
}

// 보내기 시작하지 않은 레벨은 아무도 보고할 수 없으므로 세지 않는다.
TEST(NetServerCell_UnpublishedCellsDoNotCount) {
    ReplicationTypes types;
    CellBed bed(types);
    ServerLevel& level = bed.Open(1, false);
    const NetObjectId id = bed.Spawn(10.0);
    bed.Pass();
    CHECK(bed.Has(id));
    REQUIRE(bed.Server().Levels().Publish(level.id));
    const NetObjectId fresh = bed.Spawn(10.0);
    bed.Pass(4);
    CHECK((bed.Has(id) && !bed.Has(fresh)));
}

TEST(NetServerCell_OnlyOwnersAndPinsWin) {
    ReplicationTypes types;
    CellBed bed(types);
    (void)bed.Open(1);
    const NetObjectId owned = bed.Spawn(10.0);
    const NetObjectId pinned = bed.Spawn(10.0);
    const NetObjectId needed = bed.Spawn(10.0);
    const NetObjectId always = bed.Spawn(10.0);
    CHECK(bed.Server().SetOwner(owned, bed.connections[0]));
    const uint32 pins[] = {pinned.Index()};
    bed.Interest().SetPins(bed.connections[0], pins);
    REQUIRE(bed.Interest().TryAddDependency(owned.Index(), needed.Index()));
    CHECK(bed.Server().SetFilter(always, NetObjectFilter::Always, false));
    bed.Pass(2);
    CHECK((bed.Has(owned) && bed.Has(pinned) && !bed.Has(needed) && bed.Has(always)));
}

// 묶음은 뿌리의 셀을 본다. 뿌리가 바뀐 패스에는 새 뿌리의 것을 본다.
TEST(NetServerCell_GroupsFollowTheRoot) {
    ReplicationTypes types;
    CellBed bed(types);
    bed.StopWaiting();
    (void)bed.Open(1);
    bed.Pass();
    const NetObjectId car = bed.Spawn(250.0);
    const NetObjectId rider = bed.Spawn(10.0);
    bed.Interest().SetRoot(rider.Index(), car.Index());
    bed.Pass();
    CHECK((bed.Has(car) && bed.Has(rider)));
    // 내린 자리에는 셀이 없다. 목록을 구한 적이 없으면 그대로 두고, 구하면 지연 없이 나간다.
    bed.Interest().SetRoot(rider.Index(), rider.Index());
    bed.canFind = false;
    bed.Pass(4);
    CHECK((bed.Has(car) && bed.Has(rider)));
    bed.canFind = true;
    bed.Pass();
    CHECK((bed.Has(car) && !bed.Has(rider)));

    bed.MoveTo(car, 10.0);
    bed.Interest().SetRequiresCell(car.Index(), false);
    bed.Interest().SetRoot(rider.Index(), car.Index());
    bed.Pass();
    CHECK((bed.Has(car) && bed.Has(rider)));
}

// 셀을 찾지 못한 묶음은 판정받지 않은 것이다. 새로 보내지 않고 신뢰 RPC를 쥔다.
TEST(NetServerCell_UnknownCellsHoldTheCalls) {
    ReplicationTypes types;
    CellBed bed(types);
    bed.Pass();
    bed.SetTick(1.0);
    bed.canFind = false;
    const NetObjectId id = bed.Spawn(10.0);
    const NetObjectId rider = bed.Spawn(10.0, false);
    bed.Interest().SetRoot(rider.Index(), id.Index());
    bed.Tell(0, 1);
    bed.Tell(1, 5);
    bed.Pass(3);
    CHECK((!bed.Has(id) && !bed.Interest().IsSettled(id.Index())));
    CHECK((!bed.Has(rider) && !bed.Interest().IsSettled(rider.Index())));
    bed.Tell(0, 2);
    CHECK(bed.Server().Rpcs().HeldCalls() == 3);
    bed.canFind = true;
    bed.Pass();
    CHECK((bed.Has(id) && bed.Interest().IsSettled(id.Index())));
    bed.Pass(2);
    CHECK((bed.Heard(id, {1, 2}) && bed.Heard(rider, {5})));
    CHECK(bed.Server().Rpcs().HeldCalls() == 0);

    // 껐다 켠 동안 자리가 그대로면 앞의 목록이 맞다.
    bed.canFind = false;
    bed.Interest().SetRequiresCell(id.Index(), false);
    bed.Pass();
    bed.Interest().SetRequiresCell(id.Index(), true);
    bed.Pass();
    CHECK((bed.Has(id) && bed.Interest().IsSettled(id.Index())));
}

// 셀 때문에 받지 못하는 것이 어느 셀 때문인지, 기다려 주는 것이 얼마나 남았는지를 net.why가 말한다.
TEST(NetServerCell_MissingCellsAreTold) {
    ReplicationTypes types;
    CellBed bed(types);
    WhyReader why(types, bed.Server());
    const uint32 here = bed.connections[0];
    bed.Interest().SetSettings({.cellWaitMs = 1'000});
    const NetObjectId id = bed.Spawn(75.0);
    const NetObjectId plain = bed.Spawn(75.0, false);
    bed.Pass(2);
    CHECK(why.Says(plain, here, "  cells        not required\n"));
    CHECK(why.Says(id, here, "  cells        none at its place\n"));
    CHECK(why.Says(id, here, "  => in scope: in range\n"));

    // 올렸지만 아직 내보내지 않은 셀은 치지 않는다.
    ServerLevel& level = bed.Open(1, false);
    bed.MoveTo(id, 74.0); // 자리가 바뀌어 다시 찾는다
    bed.Pass();
    CHECK(why.Says(id, here, "\"TestLevel\" is still being registered and is not counted"));
    CHECK(why.Says(id, here, "  => in scope: in range\n"));
    CHECK(bed.Server().Levels().Publish(level.id));
    bed.Pass();
    const NetObjectId fresh = bed.Spawn(75.0);
    bed.Pass(4);
    CHECK(why.Says(id, here,
                   "  cells        \"TestLevel\" is not loaded there but is awaited for 600 ms "
                   "more, so what is near already stays\n"));
    CHECK(why.Says(id, here, "  => in scope: in range\n"));
    CHECK(why.Says(fresh, here,
                   "  => out of scope: cell \"TestLevel\" is not loaded there but is awaited for "
                   "600 ms more, so what is near already stays\n"));
    bed.Pass(6);
    for (const NetObjectId each : {id, fresh}) {
        CHECK(why.Says(each, here, "  => out of scope: cell \"TestLevel\" is not loaded there\n"));
    }

    CHECK(why.Says(id, here, "  recent       left 0 passes ago: its cell is not loaded there\n"));
    CHECK(WhyReader::Has(why.Scope(here), "  2 cell not loaded there\n"));
    (void)bed.Load(1);
    bed.Pass(2);
    CHECK(why.Says(id, here, "  cells        \"TestLevel\" is loaded there\n"));
    CHECK(why.Says(id, here, "  => in scope: in range\n"));

    // 겹친 셀은 없는 것만 까닭이다. 멀기까지 하면 둘 다 적는다.
    bed.StopWaiting();
    (void)bed.Open(2);
    bed.Pass(2);
    CHECK(why.Says(id, here, "\"TestLevel\" is loaded there; \"TestLevel\" is not loaded there\n"));
    CHECK(why.Says(id, here, "  => out of scope: cell \"TestLevel\" is not loaded there\n"));
    bed.View(0, Away);
    CHECK(why.Says(id, here,
                   " cm from view 0, limit 1000 cm; cell \"TestLevel\" is not loaded "
                   "there\n"));
    // 고정한 것은 셀이 없어도 온다.
    const uint32 pins[] = {id.Index()};
    bed.Interest().SetPins(here, pins);
    CHECK(why.Says(id, here, "  => out of scope: it comes in at the next full judgement\n"));
    bed.Interest().SetPins(here, {});
    bed.View(0, 0.0);

    // 서버가 내린 셀은 다시 찾을 때까지 목록에 남지만 치지 않는다.
    bed.canFind = false;
    bed.Shut(2);
    CHECK(why.Says(id, here, "; a level that was removed is not counted\n"));
    CHECK(why.Says(id, here, "  => out of scope: it comes in at the next full judgement\n"));
    bed.canFind = true;
    bed.Pass(2);
    CHECK(why.Says(id, here, "  => in scope: in range\n"));
}

// 셀을 아직 찾지 못한 것과, 자리를 몰라 셀을 보지 않는 것이다.
TEST(NetServerCell_UnknownCellsAreTold) {
    ReplicationTypes types;
    CellBed bed(types);
    WhyReader why(types, bed.Server());
    const uint32 here = bed.connections[0];
    const NetObjectId late = bed.Spawn(10.0, false);
    bed.Pass(2);
    bed.canFind = false;
    const NetObjectId fresh = bed.Spawn(10.0);
    bed.Interest().SetRequiresCell(late.Index(), true);
    bed.Pass();
    CHECK(why.Says(fresh, here, "  cells        not known yet\n"));
    CHECK(why.Says(fresh, here, "  => out of scope: the cells at its place are not known yet\n"));
    CHECK(why.Says(late, here, "  cells        not known yet\n"));
    CHECK(!why.Why(late, here).Contains("BUG"));
    bed.canFind = true;
    bed.Pass(2);
    CHECK(why.Says(fresh, here, "  => in scope: in range\n"));
    CHECK(why.Says(late, here, "  cells        none at its place\n"));
}

// 껐다 켠 객체다. 앞에 이 번호를 쓰던 것의 목록이 남지 않는다.
TEST(NetServerCell_NewObjectsHaveNoList) {
    ReplicationTypes types;
    CellBed bed(types, 1, {.maxObjects = 3});
    const NetObjectId first = bed.Spawn(10.0);
    bed.Pass();
    CHECK(bed.Has(first));
    bed.Server().Unregister(first);
    bed.canFind = false;
    uint32 reused = 0;
    for (uint32 round = 0; round < 8; ++round) {
        bed.Pass(4);
        const NetObjectId next = bed.Spawn(10.0);
        reused += next.Index() == first.Index() ? 1 : 0;
        bed.Pass(2);
        CHECK(!bed.Has(next));
        bed.Server().Unregister(next);
    }

    CHECK(reused != 0);
}

// 조건을 끄면 셀을 모르던 것도 그 패스에 오고 자리 잡는다.
TEST(NetServerCell_DroppingTheRuleEndsTheWait) {
    ReplicationTypes types;
    CellBed bed(types);
    bed.Pass();
    bed.SetTick(1.0);
    bed.canFind = false;
    const NetObjectId id = bed.Spawn(10.0);
    bed.Pass(2);
    REQUIRE(!bed.Has(id));
    bed.Interest().SetRequiresCell(id.Index(), false);
    bed.Pass();
    CHECK((bed.Has(id) && bed.Interest().IsSettled(id.Index())));
    // 켜면 가깝던 것은 셀을 알 때까지 남는다.
    (void)bed.Open(1);
    bed.Pass();
    bed.Interest().SetRequiresCell(id.Index(), true);
    bed.Pass(3);
    CHECK(bed.Has(id));
}

// 자리를 모르는 뿌리는 어디서나 가깝다. 셀을 물을 자리가 없다.
TEST(NetServerCell_UnknownPlacesNeedNoCell) {
    ReplicationTypes types;
    CellBed bed(types);
    (void)bed.Open(1);
    RootRef<RpcEvents> root = bed.rigs[0]->server.Make<RpcEvents>();
    auto id = bed.Server().Register({.root = root.Handle(), .filter = NetObjectFilter::Spatial},
                                    bed.rigs[0]->server.context);
    REQUIRE(id);
    bed.Interest().SetRoot(id.Value().Index(), id.Value().Index());
    bed.Interest().SetRequiresCell(id.Value().Index(), true);
    bed.Pass();
    CHECK((bed.Has(id.Value()) && bed.searches == 0));
    CHECK(bed.Interest().IsSettled(id.Value().Index()));
}

// 할당에 실패하면 앞의 목록이 남고 다음 패스에 다시 찾는다.
TEST(NetServerCell_FailedListsKeepTheLast) {
    ReplicationTypes types;
    uint32 failures = 0;
    bool isDone = false;
    for (const bool hasList : {false, true}) {
        isDone = false;
        for (usize attempt = 1; !isDone; ++attempt) {
            NFailAllocator memory(types.allocator);
            ScopedNetAllocatorOverride scope(memory);
            CellBed bed(types);
            bed.StopWaiting();
            (void)bed.Open(2);
            bed.Pass();
            const NetObjectId id = bed.Spawn(10.0);
            if (hasList) {
                bed.Pass();
                REQUIRE(bed.Has(id));
            }

            bed.canFind = false;
            bed.MoveTo(id, 150.0);
            memory.FailOnAttempt(attempt);
            const auto set = bed.SetCellsOf(id.Index());
            isDone = memory.Attempts() < attempt;
            memory.DisableFailure();
            CHECK(set.IsOk() == isDone);
            failures += isDone ? 0 : 1;
            bed.Pass();
            CHECK(bed.Has(id) == (hasList && !isDone));
            CHECK(bed.searches == (hasList ? 1u : 0u) + (isDone ? 0u : 1u));
            bed.canFind = true;
            bed.Pass();
            CHECK(!bed.Has(id));
            REQUIRE(attempt < 20);
        }
    }

    CHECK(failures >= 3);
}

TEST(NetServerCell_FailedLevelsLeaveNoWait) {
    ReplicationTypes types;
    bool isDone = false;
    uint32 failures = 0;
    for (usize attempt = 1; !isDone; ++attempt) {
        NFailAllocator memory(types.allocator);
        ScopedNetAllocatorOverride scope(memory);
        CellBed bed(types);
        const NetObjectId id = bed.Spawn(10.0);
        bed.Pass();
        memory.FailOnAttempt(attempt);
        const bool isOpen = bed.rigs[0]->TryOpen(1, {.members = 1, .publish = false}) != nullptr;
        isDone = memory.Attempts() < attempt;
        memory.DisableFailure();
        failures += isOpen ? 0 : 1;
        if (!isOpen) {
            (void)bed.Open(1, false);
        }

        REQUIRE(bed.Server().Levels().Publish(bed.rigs[0]->FindOpen(1)->id));
        bed.Pass(4);
        CHECK(bed.Has(id));
        REQUIRE(attempt < 200);
    }

    CHECK(failures > 3);
}

// 마구 바꾸며 따로 세운 규칙과 견준다. 한 패스가 100 ms라 모두 전체 판정이다.
class RandomCells {
public:
    static constexpr uint32 Objects = 10;
    static constexpr uint32 WaitMs = 700;

    RandomCells(ReplicationTypes& types, uint32 seed) noexcept
        : bed_(types, MaxClients), random_(static_cast<int32>(seed)) {
        bed_.Interest().SetSettings({.cellWaitMs = WaitMs});
        for (uint32 at = 0; at < Objects; ++at) {
            Spawn(at);
        }
    }

    bool Step() noexcept {
        for (uint32 changes = random_.NextUInt32Below(5); changes != 0; --changes) {
            Change();
        }

        bed_.canFind = random_.NextUInt32Below(6) != 0;
        Pass();
        for (uint32 at = 0; at < MaxClients; ++at) {
            for (const Model& model : models_) {
                CHECK(bed_.Server().MatchesScope(bed_.connections[at], model.id));
            }
        }

        return Agrees();
    }

    uint32 nearCount = 0;
    uint32 hiddenCount = 0;
    uint32 waitedCount = 0;

private:
    struct Model {
        NetObjectId id;
        double x = 0.0;
        bool needsCell = false;
        bool hasList = false;
        // 목록에 든 레벨을 올린 차례다. 0이면 없다.
        uint32 list[MaxKey + 1] = {};
        bool near[MaxClients] = {};
        uint32 leftPasses[MaxClients] = {}; // 0이면 떠나는 중이 아니다
    };

    double PickPlace() noexcept {
        constexpr double Places[] = {10.0, 75.0, 150.0, 250.0, 350.0, Away};
        return Places[random_.NextUInt32Below(6)];
    }

    void Spawn(uint32 at) noexcept {
        Model& model = models_[at];
        model = Model{};
        model.x = PickPlace();
        model.needsCell = random_.NextUInt32Below(4) != 0;
        model.id = bed_.Spawn(model.x, model.needsCell);
    }

    void Change() noexcept {
        const uint32 at = random_.NextUInt32Below(Objects);
        const uint32 client = random_.NextUInt32Below(MaxClients);
        const uint64 key = 1 + random_.NextUInt32Below(MaxKey);
        switch (random_.NextUInt32Below(8)) {
        case 0:
        case 1:
            models_[at].x = PickPlace();
            bed_.MoveTo(models_[at].id, models_[at].x);
            break;
        case 2:
            models_[at].needsCell = !models_[at].needsCell;
            bed_.Interest().SetRequiresCell(models_[at].id.Index(), models_[at].needsCell);
            break;
        case 3:
            bed_.Server().Unregister(models_[at].id);
            Spawn(at);
            break;
        case 4:
            if (opened_[key] != 0) {
                bed_.Shut(key);
                opened_[key] = 0;
                for (bool (&waits)[MaxKey + 1] : waits_) {
                    waits[key] = false;
                }
            }

            break;
        case 5:
            if (opened_[key] == 0) {
                for (uint32 number = 0; number < MaxClients; ++number) {
                    waits_[number][key] = !Holds(number, key);
                }

                (void)bed_.Open(key);
                opened_[key] = ++openings_;
                waitedPasses_[key] = 0;
            }

            break;
        default:
            if (bed_.serials[client][key] == 0) {
                (void)bed_.Load(key, client);
                loads_[client][key] = true;
            } else {
                bed_.Unload(key, client);
            }

            break;
        }
    }

    bool Holds(uint32 client, uint64 key) noexcept {
        const NetLevelLink link =
            bed_.Server().Levels().LinkOf(bed_.connections[client], LevelRig::KeyOf(key));
        return link != NetLevelLink::None && link != NetLevelLink::Closing;
    }

    void Pass() noexcept {
        for (uint32 client = 0; client < MaxClients; ++client) {
            bed_.Hear(client);
            for (uint64 key = 1; key <= MaxKey; ++key) {
                // 새로 올린 것을 들었을 때만 끝난다. 다시 내렸어도 그렇다.
                if (loads_[client][key]) {
                    waits_[client][key] = false;
                    loads_[client][key] = false;
                }
            }
        }

        bed_.Find();
        for (uint64 key = 1; key <= MaxKey; ++key) {
            if (opened_[key] != 0 && ++waitedPasses_[key] > WaitMs / 100) {
                for (bool (&waits)[MaxKey + 1] : waits_) {
                    waits[key] = false;
                }
            }
        }

        // 닫음을 보내기 앞의 상태로 견준다.
        for (Model& model : models_) {
            Judge(model);
        }

        bed_.rigs[0]->server.Pass();
        for (uint32 client = 0; client < MaxClients; ++client) {
            bed_.Send(client);
        }
    }

    void Judge(Model& model) noexcept {
        if (bed_.canFind && model.needsCell) {
            model.hasList = true;
            for (uint64 key = 1; key <= MaxKey; ++key) {
                const Floor& floor = bed_.floors[key];
                model.list[key] = floor.min <= model.x && model.x <= floor.max ? opened_[key] : 0;
            }
        }

        for (uint32 client = 0; client < MaxClients; ++client) {
            bool& isNear = model.near[client];
            bool isBlocked = model.needsCell && !model.hasList && !isNear;
            for (uint64 key = 1; model.needsCell && model.hasList && key <= MaxKey; ++key) {
                if (model.list[key] == 0 || model.list[key] != opened_[key] || Holds(client, key)) {
                    continue;
                }

                const bool isWaited = isNear && waits_[client][key];
                waitedCount += isWaited ? 1 : 0;
                isBlocked = isBlocked || !isWaited;
            }

            hiddenCount += isBlocked && model.x != Away ? 1 : 0;
            if (model.x != Away && !isBlocked) {
                isNear = true;
                model.leftPasses[client] = 0;
            } else if (isNear && (isBlocked || ++model.leftPasses[client] > 2)) {
                isNear = false;
                model.leftPasses[client] = 0;
            }

            nearCount += isNear ? 1 : 0;
        }
    }

    bool Agrees() noexcept {
        for (uint32 at = 0; at < Objects; ++at) {
            const Model& model = models_[at];
            for (uint32 client = 0; client < MaxClients; ++client) {
                const uint32 connection = bed_.connections[client];
                if (bed_.Interest().IsNear(connection, model.id.Index()) != model.near[client]) {
                    printf("object %u at %g, client %u: expected %d\n", at, model.x, client,
                           model.near[client] ? 1 : 0);
                    return false;
                }
            }

            if (bed_.Interest().IsSettled(model.id.Index()) == false &&
                (!model.needsCell || model.hasList)) {
                printf("object %u is not settled\n", at);
                return false;
            }
        }

        return true;
    }

    CellBed bed_;
    RandomStream random_;
    Model models_[Objects];
    uint32 opened_[MaxKey + 1] = {};
    uint32 waitedPasses_[MaxKey + 1] = {};
    uint32 openings_ = 0;
    bool waits_[MaxClients][MaxKey + 1] = {};
    bool loads_[MaxClients][MaxKey + 1] = {};
};

TEST(NetServerCell_RandomChangesFollowTheRules) {
    uint32 nearCount = 0;
    uint32 hiddenCount = 0;
    uint32 waitedCount = 0;
    for (uint32 seed = 1; seed <= 12; ++seed) {
        ReplicationTypes types;
        RandomCells cells(types, seed);
        for (uint32 step = 0; step < 150; ++step) {
            if (!cells.Step()) {
                printf("seed %u, step %u\n", seed, step);
                CHECK(false);
                return;
            }
        }

        nearCount += cells.nearCount;
        hiddenCount += cells.hiddenCount;
        waitedCount += cells.waitedCount;
    }

    CHECK((nearCount > 5'000 && hiddenCount > 2'000 && waitedCount > 300));
}

} // namespace net_server_cell_tests_file
} // namespace rocks::net::test
