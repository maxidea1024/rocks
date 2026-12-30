#include "NetServerFilterTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/NFailAllocator.h>
#include <stdio.h>

// 거리로 정한 범위가 레코드와 RPC에 닿는 자리다(Docs/Design/GameNetworking 7.12–7.17절). 거리를
// 재는 규칙은 NetInterestTests.cpp에 있다.
namespace rocks::net::test {
namespace net_server_interest_tests_file {

using namespace reflection_fixture;
using namespace server_interest;
using rocks::test::NFailAllocator;
using server_filter::TestFilter;

TEST(NetServerInterest_OnlyNearConnectionsReceive) {
    ReplicationTypes types;
    InterestBed scene(types);
    const auto here = scene.Spawn(0.0);
    const auto there = scene.Spawn(Away);
    const auto nowhere = scene.Spawn(Away / 2.0);
    // 판정하기 앞에는 아무도 받지 않는다.
    CHECK((!scene.Has(here.id, 0) && !scene.Has(there.id, 1)));
    scene.Sync();
    CHECK((scene.Has(here.id, 0) && !scene.Has(here.id, 1)));
    CHECK((!scene.Has(there.id, 0) && scene.Has(there.id, 1)));
    CHECK((!scene.Has(nowhere.id, 0) && !scene.Has(nowhere.id, 1)));
    CHECK((scene.bed.On(here, 0) != nullptr && scene.bed.On(here, 1) == nullptr));
    CHECK((scene.bed.Client(0).host.spawned == 1 && scene.bed.Client(1).host.spawned == 1));

    // 건너편으로 간다. 새 쪽에는 바로 생기고 옛 쪽에서는 지연 뒤에 없어진다.
    scene.Place(here.id, Away);
    scene.Sync();
    CHECK((scene.Has(here.id, 0) && scene.Has(here.id, 1)));
    CHECK(scene.Interest().IsLeaving(scene.bed.Connection(0), here.id.Index()));
    scene.Sync(3);
    CHECK((scene.State(here.id, 0) == NetRecordState::None && scene.Has(here.id, 1)));
    CHECK((scene.bed.On(here, 0) == nullptr && scene.bed.Client(0).host.destroyed == 1));
}

TEST(NetServerInterest_FlickerKeepsTheRecord) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    const auto object = scene.Spawn(0.0);
    scene.Sync(2);
    const uint8 stream = scene.Server().RpcPeerOf(scene.bed.Connection(), object.id).stream;
    for (uint32 round = 0; round < 40; ++round) {
        scene.Place(object.id, Away);
        scene.Sync();
        scene.bed.Server(object).SendTell(static_cast<int32>(round) + 1);
        CHECK(scene.bed.last.drop == NetRpcDrop::None);
        scene.Place(object.id, 0.0);
        scene.Sync();
    }

    CHECK(scene.Server().RpcPeerOf(scene.bed.Connection(), object.id).stream == stream);
    CHECK((scene.bed.Client().host.spawned == 1 && scene.bed.Client().host.destroyed == 0));
    CHECK(scene.bed.Heard(object, 1, 40));
}

// 파괴의 확인을 기다리는 동안 돌아온다. 회차가 한 바퀴를 넘게 드나들어도 끝은 맞는다.
TEST(NetServerInterest_ReturnsWhileLeaving) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    scene.Interest().SetSettings({.leaveDelayMs = 0});
    const auto object = scene.Spawn(0.0);
    TestPacket packets[24];
    for (uint32 round = 0; round < 24; ++round) {
        scene.Place(object.id, round % 2 == 0 ? 0.0 : Away);
        scene.bed.Pass();
        scene.bed.Write(packets[round]);
        CHECK(scene.bed.Read(packets[round]) == ErrorCode::None);
    }

    scene.Place(object.id, 0.0);
    scene.bed.Pass();
    for (uint32 round = 0; round < 24; ++round) {
        scene.bed.Resolve(packets[round], round % 3 != 0);
    }

    scene.Sync(4);
    CHECK((scene.State(object.id) == NetRecordState::Present && scene.bed.On(object) != nullptr));
    scene.bed.Server(object).SendTell(1);
    scene.Sync(2);
    CHECK(scene.bed.HeardCount(object) == 1);
}

// 막 만든 객체의 신뢰 RPC다. 판정이 받을 연결을 정할 때까지 쥔다.
TEST(NetServerInterest_FirstCallsReachTheNear) {
    ReplicationTypes types;
    constexpr uint32 Count = NetInterest::MaxInstant + 4;
    InterestBed scene(types, 2, {.maxObjects = Count + 8});
    scene.bed.server.tickMs = 1.0; // 전체 판정이 드물다
    scene.Sync(3);
    Array<InterestBed::Object> objects(types.allocator);
    for (uint32 number = 0; number < Count; ++number) {
        CHECK(objects.TryPushBack(scene.Spawn(number % 2 == 0 ? 0.0 : Away)));
        if (number % 16 < 2) {
            scene.bed.Server(objects.Last()).SendTell(1);
            scene.bed.Server(objects.Last()).SendTell(2);
            CHECK(scene.bed.last.drop == NetRpcDrop::None);
        }
    }

    scene.Sync(2);
    CHECK(scene.Interest().Counts().fullForced == 0); // 앞의 패스에서만 넘쳤다
    bool isRight = true;
    for (uint32 number = 0; number < Count; ++number) {
        const uint32 receiver = number % 2;
        const auto& object = objects[number];
        isRight = isRight && scene.bed.On(object, receiver) != nullptr &&
                  scene.bed.On(object, 1 - receiver) == nullptr;
        isRight = isRight && (number % 16 >= 2 || scene.bed.Heard(object, 1, 2, receiver));
    }

    CHECK(isRight);
}

// 묶음이 없어 판정받지 못한 패스다. 받을 연결이 없다고 버리지 않는다.
TEST(NetServerInterest_CallsWaitForTheFirstJudgement) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    const auto object = scene.bed.Add({.filter = NetObjectFilter::Spatial, .sync = false});
    scene.bed.Server(object).SendTell(1);
    CHECK(scene.bed.last.drop == NetRpcDrop::None);
    scene.Sync(3);
    CHECK((!scene.Has(object.id) && scene.bed.Rpcs().HeldCalls() == 1));
    scene.bed.Server(object).SendTell(2);
    scene.Place(object.id, 0.0);
    scene.Sync();
    CHECK((scene.bed.Heard(object, 1, 2) && scene.bed.Rpcs().HeldCalls() == 0));
}

// 등록하거나 접속한 프레임에 필터를 바꿔도 먼 객체는 한 번도 가지 않는다.
TEST(NetServerInterest_NothingFarIsEverSent) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    const auto fresh = scene.bed.Add({.sync = false});
    CHECK(scene.Has(fresh.id));
    scene.SetFilter(fresh.id, NetObjectFilter::Spatial);
    scene.Place(fresh.id, Away);
    CHECK(!scene.Has(fresh.id));
    const auto old = scene.bed.Add({.sync = false});
    scene.Sync(2);
    CHECK((scene.Has(old.id) && scene.bed.Client().host.spawned == 1));

    ClientSide late(types);
    auto added = scene.Server().AddConnection(0);
    REQUIRE(added);
    const uint32 connection = added.Value();
    CHECK(scene.Server().RecordState(connection, old.id) == NetRecordState::Creating);
    scene.SetFilter(old.id, NetObjectFilter::Spatial);
    scene.Place(old.id, Away);
    CHECK((scene.Server().RecordState(connection, old.id) == NetRecordState::None));
    CHECK(scene.Has(old.id)); // 받던 연결은 지연 동안 남는다
    const Vec3d views[] = {{0.0, 0.0, 0.0}};
    scene.Interest().SetViews(connection, views);
    for (uint32 pass = 0; pass < 6; ++pass) {
        scene.Sync();
        (void)Deliver(scene.bed.server, late, connection);
    }

    CHECK((late.host.spawned == 0 && scene.bed.Client().host.destroyed == 1));
    CHECK(scene.bed.Client().host.spawned == 1);
    scene.Server().RemoveConnection(connection);
}

// 한 프레임에 여러 번 바꿔도, 계속 받을 연결의 회차와 쌓인 신뢰 RPC가 그대로다.
TEST(NetServerInterest_FilterChangesKeepTheNear) {
    ReplicationTypes types;
    InterestBed scene(types);
    const auto object = scene.bed.Add();
    scene.Sync();
    const uint8 stream = scene.Server().RpcPeerOf(scene.bed.Connection(), object.id).stream;
    scene.bed.Server(object).SendTell(1);
    scene.SetFilter(object.id, NetObjectFilter::Spatial);
    CHECK((scene.Has(object.id, 0) && scene.Has(object.id, 1)));
    scene.SetFilter(object.id, NetObjectFilter::Always);
    scene.SetFilter(object.id, NetObjectFilter::Spatial);
    scene.Place(object.id, 0.0);
    scene.bed.Server(object).SendTell(2);
    scene.Sync();
    CHECK(!scene.Interest().IsLeaving(scene.bed.Connection(0), object.id.Index()));
    CHECK((scene.bed.Heard(object, 1, 2, 0) && scene.bed.Heard(object, 1, 2, 1)));
    scene.Sync(4);
    CHECK((scene.State(object.id, 1) == NetRecordState::None && scene.Has(object.id, 0)));

    // 다시 모두에게 간다. 가까웠던 쪽은 끊기지 않는다.
    scene.SetFilter(object.id, NetObjectFilter::Always);
    CHECK((scene.Has(object.id, 0) && scene.Has(object.id, 1)));
    scene.Sync(2);
    CHECK(scene.Server().RpcPeerOf(scene.bed.Connection(), object.id).stream == stream);
    CHECK((scene.bed.Client(0).host.spawned == 1 && scene.bed.Client(1).host.spawned == 2));
}

// 필터를 바꾼 표시가 남은 채 끝난 것을 다음 판정이 되살리지 않는다.
TEST(NetServerInterest_EndedObjectsAreNotRevived) {
    ReplicationTypes types;
    InterestBed scene(types);
    const uint32 awaiting = scene.Server().AwaitingReuse();
    for (const bool stops : {false, true}) {
        const auto object = scene.bed.Add();
        scene.Sync(2);
        scene.SetFilter(object.id, NetObjectFilter::Spatial);
        scene.Place(object.id, 0.0);
        if (stops) {
            scene.Server().StopReplication(object.id, scene.bed.server.context);
        } else {
            scene.Server().Unregister(object.id);
            CHECK(scene.State(object.id) == NetRecordState::Destroying);
        }

        scene.Sync(4);
        CHECK((scene.State(object.id, 0) == NetRecordState::None &&
               scene.State(object.id, 1) == NetRecordState::None));
        CHECK(scene.Server().AwaitingReuse() == awaiting);
        for (const uint32 at : {0u, 1u}) {
            const auto& host = scene.bed.Client(at).host;
            CHECK((host.destroyed == 1 && host.detached == (stops ? 1u : 0u)));
            CHECK(host.spawned == (stops ? 2u : 1u));
        }
    }
}

// 소유는 거리를 이긴다. 얻으면 바로 오고 잃으면 지연 뒤에 간다.
TEST(NetServerInterest_OwnersReceiveFromAfar) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    const auto object = scene.Spawn(Away);
    const auto born = scene.Spawn(Away, {.owner = 0});
    scene.Sync(2);
    CHECK((!scene.Has(object.id) && scene.Has(born.id)));
    REQUIRE(scene.Server().SetOwner(object.id, scene.bed.Connection()));
    CHECK(scene.Has(object.id));
    scene.bed.Server(object).SendAnswer(1);
    CHECK(scene.bed.last.drop == NetRpcDrop::None);
    scene.Sync(5);
    CHECK(scene.bed.Heard(object, 1, 1));
    REQUIRE(scene.Server().SetOwner(object.id, 0));
    CHECK(scene.Has(object.id));
    scene.Sync();
    CHECK((scene.Has(object.id) && scene.bed.Client().host.destroyed == 0));
    scene.Sync(3);
    CHECK((!scene.Has(object.id) && scene.bed.Client().host.destroyed == 1));

    // 판정하기 앞에 얻고 잃으면 아무것도 가지 않는다.
    REQUIRE(scene.Server().SetOwner(object.id, scene.bed.Connection()));
    REQUIRE(scene.Server().SetOwner(object.id, 0));
    scene.Sync(2);
    CHECK((!scene.Has(object.id) && scene.bed.Client().host.spawned == 2));
}

// 그룹은 무엇도 이기지 못한다. 열리면 같은 패스에 의존한 것까지 간다.
TEST(NetServerInterest_NothingBeatsTheGroup) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    scene.bed.server.tickMs = 1.0;
    const uint32 connection = scene.bed.Connection();
    auto group = scene.Server().AddGroup("Hidden");
    REQUIRE(group);
    const auto pinned = scene.Spawn(Away);
    const auto owned = scene.Spawn(Away, {.owner = 0});
    const auto source = scene.Spawn(0.0);
    const auto target = scene.Spawn(Away);
    const auto everyone = scene.bed.Add({.sync = false});
    const auto friendly = scene.Spawn(Away);
    REQUIRE(scene.Interest().TryAddDependency(source.id.Index(), target.id.Index()));
    REQUIRE(scene.Interest().TryAddDependency(everyone.id.Index(), friendly.id.Index()));
    const uint32 pins[] = {pinned.id.Index()};
    scene.Interest().SetPins(connection, pins);
    for (const NetObjectId id : {pinned.id, owned.id, target.id, everyone.id}) {
        REQUIRE(scene.Server().SetObjectGroup(id, group.Value()));
    }

    scene.Sync(70); // 전체 판정이 든다
    CHECK((scene.Has(source.id) && scene.bed.Client().host.spawned == 1));

    REQUIRE(scene.Server().SetGroupMember(group.Value(), connection, true));
    scene.Sync();
    CHECK(scene.Interest().Counts().full == 0);
    CHECK((scene.Has(pinned.id) && scene.Has(owned.id) && scene.Has(target.id)));
    CHECK((scene.Has(everyone.id) && scene.Has(friendly.id)));

    // 닫으면 그 자리에서 나간다.
    REQUIRE(scene.Server().SetGroupMember(group.Value(), connection, false));
    CHECK((!scene.Has(pinned.id) && !scene.Has(owned.id) && !scene.Has(target.id)));
    CHECK((!scene.Has(everyone.id) && scene.Has(source.id)));
    scene.Sync(2);
    CHECK(scene.bed.Client().host.destroyed == 4);
}

// 가까운 자식을 먼 부모에 붙인다. 판정이 둘을 함께 정한다.
TEST(NetServerInterest_AttachedObjectsMoveTogether) {
    ReplicationTypes types;
    InterestBed scene(types);
    const auto parent = scene.Spawn(Away);
    const auto child = scene.Spawn(0.0);
    scene.Sync(2);
    CHECK((scene.Has(child.id, 0) && !scene.Has(parent.id, 0)));
    CHECK((!scene.Has(child.id, 1) && scene.Has(parent.id, 1)));
    CHECK(!scene.Server().IsSeenWith(child.id, parent.id));
    scene.Place(child.id, 0.0, parent.id);
    CHECK(scene.Server().IsSeenWith(child.id, parent.id));
    // 그룹을 바꾸면 범위를 다시 정한다. 판정하기 앞이어도 자식이 나갔다 오지 않는다.
    auto group = scene.Server().AddGroup("Both");
    REQUIRE(group);
    for (const uint32 at : {0u, 1u}) {
        REQUIRE(scene.Server().SetGroupMember(group.Value(), scene.bed.Connection(at), true));
    }

    REQUIRE(scene.Server().SetObjectGroup(child.id, group.Value()));
    CHECK(scene.Has(child.id, 0));
    scene.Sync();
    CHECK((scene.Has(child.id, 0) && scene.Has(parent.id, 0)));
    CHECK((scene.Has(child.id, 1) && scene.Has(parent.id, 1)));
    scene.Sync(4);
    CHECK((!scene.Has(child.id, 0) && !scene.Has(parent.id, 0)));
    CHECK((scene.Has(child.id, 1) && scene.Has(parent.id, 1)));
    CHECK((scene.bed.Client(0).host.spawned == 2 && scene.bed.Client(1).host.spawned == 2));
}

// 모두에게 가던 깃발을 Spatial로 바꿔 멀리 있는 차에 붙인다. 차가 모든 연결에 생기지 않는다.
TEST(NetServerInterest_InheritedChildDoesNotSpreadItsParent) {
    ReplicationTypes types;
    InterestBed scene(types);
    const auto car = scene.Spawn(Away);
    const auto flag = scene.bed.Add({.sync = false});
    scene.Sync(2);
    scene.SetFilter(flag.id, NetObjectFilter::Spatial);
    scene.Place(flag.id, Away, car.id);
    CHECK((scene.Has(flag.id, 0) && scene.Has(flag.id, 1)));
    scene.Sync(5);
    CHECK((!scene.Has(flag.id, 0) && !scene.Has(car.id, 0)));
    CHECK((scene.Has(flag.id, 1) && scene.Has(car.id, 1)));
    CHECK((scene.bed.Client(0).host.spawned == 1 && scene.bed.Client(1).host.spawned == 2));
    CHECK(scene.bed.Client(1).host.destroyed == 0);
}

TEST(NetServerInterest_SeenWithFollowsTheTable) {
    ReplicationTypes types;
    InterestBed scene(types);
    auto group = scene.Server().AddGroup("Team");
    REQUIRE(group);
    const uint32 first = scene.bed.Connection(0);
    const uint32 second = scene.bed.Connection(1);
    const auto child = scene.Spawn(0.0);
    const auto parent = scene.Spawn(0.0);
    const auto set = [&](const RpcEventBed::Object& object, NetObjectFilter filter,
                         uint32 owner = 0, bool keep = false, NetGroupId in = {}) noexcept {
        CHECK(scene.Server().SetAudience(
            object.id,
            {.filter = filter, .keepWhenOutOfScope = keep, .owner = owner, .group = in}));
    };
    const auto seen = [&]() noexcept { return scene.Server().IsSeenWith(child.id, parent.id); };
    using enum NetObjectFilter;

    // Always 부모다.
    set(parent, Always);
    for (const NetObjectFilter filter : {Always, OwnerOnly, Spatial}) {
        set(child, filter, first, true);
        CHECK(seen());
    }

    set(parent, Always, 0, false, group.Value());
    set(child, Spatial);
    CHECK(!seen());
    set(child, Spatial, 0, true, group.Value());
    CHECK(!seen()); // 부모만 없어진다
    set(child, Spatial, 0, false, group.Value());
    CHECK(seen());

    // Spatial 부모다.
    set(parent, Spatial);
    set(child, Spatial);
    CHECK(!seen()); // 둘 다 묶음이 없다
    scene.Place(parent.id, 0.0);
    scene.Place(child.id, 0.0);
    CHECK(!seen());
    scene.Place(child.id, 0.0, parent.id);
    CHECK((seen() && scene.Server().IsSeenWith(parent.id, child.id)));
    set(child, Always);
    CHECK(!seen());
    set(child, OwnerOnly);
    CHECK(!seen());
    set(parent, Spatial, first);
    set(child, OwnerOnly, second);
    CHECK(!seen());
    set(child, OwnerOnly, first);
    CHECK(seen());

    // OwnerOnly 부모다.
    set(parent, OwnerOnly, first);
    CHECK(seen());
    set(child, OwnerOnly, second);
    CHECK(!seen());
    set(child, Spatial, first);
    CHECK(!seen());
}

// 뿌리를 읽지 못해 복제가 멈췄다. 구성원은 판정을 기다리며 있던 그대로다.
TEST(NetServerInterest_MembersOutliveTheRoot) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    auto root = scene.Spawn(0.0);
    const auto child = scene.Spawn(0.0);
    scene.Place(child.id, 0.0, root.id);
    scene.Sync(2);
    root.root.Reset();
    REQUIRE(scene.bed.server.registry.Collect(scene.bed.server.access));
    scene.Sync(2);
    CHECK((!scene.Server().IsRegistered(root.id) && scene.Has(child.id)));
    uint32 asked = 0;
    scene.Interest().VisitUngrouped([&](uint32 index) noexcept {
        ++asked;
        CHECK(index == child.id.Index());
    });
    CHECK(asked == 1);
    // 그 번호를 받은 새 객체는 관계가 없다.
    scene.Place(child.id, Away);
    scene.Sync(4);
    CHECK(!scene.Has(child.id));
}

// 끝내는 중인 객체는 멀어져도 마지막 값까지 간다.
TEST(NetServerInterest_StoppedObjectsKeepTheirReceivers) {
    ReplicationTypes types;
    InterestBed scene(types);
    const auto object = scene.Spawn(0.0);
    scene.Sync(2);
    scene.Place(object.id, Away);
    scene.Sync(); // 떠나는 중이고 건너편에도 생겼다
    scene.bed.Server(object).score = 77;
    scene.bed.server.Mark(object.root.Handle(), "score");
    scene.Server().StopReplication(object.id, scene.bed.server.context);
    CHECK((scene.Has(object.id, 0) && scene.Has(object.id, 1)));
    scene.bed.Pass();
    scene.bed.Pass();
    scene.bed.Pass();
    CHECK((scene.Has(object.id, 0) && scene.Has(object.id, 1)));
    scene.Sync(3);
    for (const uint32 at : {0u, 1u}) {
        CHECK(
            (scene.bed.Client(at).host.detached == 1 && scene.bed.Client(at).host.destroyed == 0));
    }

    // 자리를 다시 쓴다. 앞의 것이 가까웠던 연결에 가지 않는다.
    for (uint32 number = 0; number < 40; ++number) {
        const auto next = scene.Spawn(Away / 2.0);
        scene.Sync();
        CHECK((!scene.Has(next.id, 0) && !scene.Has(next.id, 1)));
        scene.Server().Unregister(next.id);
    }
}

// 번호를 다시 받은 연결은 앞 연결의 둘레를 물려받지 않는다.
TEST(NetServerInterest_ConnectionNumbersStartClean) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    const auto object = scene.Spawn(Away);
    auto added = scene.Server().AddConnection(0);
    REQUIRE(added);
    const Vec3d views[] = {{Away, 0.0, 0.0}};
    scene.Interest().SetViews(added.Value(), views);
    CHECK(!scene.Interest().HasJudged(added.Value()));
    scene.Sync();
    CHECK(scene.Interest().HasJudged(added.Value()));
    CHECK(scene.Server().RecordState(added.Value(), object.id) == NetRecordState::Creating);
    scene.Server().RemoveConnection(added.Value());
    auto next = scene.Server().AddConnection(0);
    REQUIRE((next && next.Value() == added.Value()));
    CHECK(!scene.Interest().HasJudged(next.Value()));
    scene.Sync(2);
    CHECK(scene.Server().RecordState(next.Value(), object.id) == NetRecordState::None);
    scene.Server().RemoveConnection(next.Value());
}

// 레벨에 놓인 객체다. 멀면 멈추고 돌아오면 잇는다. 번호가 가는 중에 정해진 것도 도착하면 맞는다.
TEST(NetServerInterest_PlacedObjectsPause) {
    ReplicationTypes types;
    SpatialLevel scene(types);
    (void)scene.rig.Load(1);
    scene.rig.Exchange();
    CHECK(scene.rig.RecordOf(scene.ids[0]) == NetRecordState::Present);
    CHECK(scene.rig.RecordOf(scene.ids[3]) == NetRecordState::Paused);
    scene.Place(0, Away);
    scene.Place(3, 0.0);
    scene.rig.Exchange(5);
    CHECK(scene.rig.RecordOf(scene.ids[0]) == NetRecordState::Paused);
    CHECK(scene.rig.RecordOf(scene.ids[3]) == NetRecordState::Present);
    scene.Place(0, 0.0);
    scene.rig.Exchange(2);
    CHECK(
        (scene.rig.RecordOf(scene.ids[0]) == NetRecordState::Present && scene.rig.HasConverged()));
}

// 번호가 가는 중에 끝냈다. 도착하면 가까웠던 것은 마지막 값을 받고, 멀던 것은 끝만 듣는다.
TEST(NetServerInterest_LastValuesWaitForTheNumbers) {
    ReplicationTypes types;
    SpatialLevel scene(types);
    (void)scene.rig.Load(1);
    scene.rig.Report();
    while (scene.rig.HearReport()) {
    }

    scene.rig.Speak();
    REQUIRE(scene.rig.RecordOf(scene.ids[0]) == NetRecordState::Binding);
    scene.rig.Speak();
    CHECK(
        scene.rig.server.replication.Interest().IsNear(scene.rig.connection, scene.ids[0].Index()));
    scene.rig.server.replication.StopReplication(scene.ids[0], scene.rig.server.context);
    scene.rig.server.replication.StopReplication(scene.ids[3], scene.rig.server.context);
    scene.rig.Speak();
    while (scene.rig.HearMessage()) {
    }

    CHECK(scene.rig.RecordOf(scene.ids[0]) == NetRecordState::Present);
    CHECK(scene.rig.RecordOf(scene.ids[3]) == NetRecordState::Destroying);
    scene.rig.Exchange(4);
    CHECK((scene.rig.client.host.detached == 2 && scene.rig.client.host.destroyed == 0));
}

// 번호가 가는 중에 부른 신뢰 RPC다. 가까운 것은 번호가 도착할 때까지 쥐고, 먼 것은 받을 연결이
// 없다.
TEST(NetServerInterest_CallsWaitForTheNumbers) {
    ReplicationTypes types;
    SpatialLevel scene(types);
    NetServerReplication& server = scene.rig.server.replication;
    server.Rpcs().Configure({}, &scene.rig.server.stats);
    RootRef<RpcEvents> heard = scene.rig.server.Make<RpcEvents>();
    RootRef<RpcEvents> remote = scene.rig.server.Make<RpcEvents>();
    CHECK(server.AddSubobject(scene.ids[0], heard.Handle(), scene.rig.server.context));
    CHECK(server.AddSubobject(scene.ids[3], remote.Handle(), scene.rig.server.context));
    (void)scene.rig.Load(1);
    scene.rig.Report();
    while (scene.rig.HearReport()) {
    }

    scene.rig.Speak();
    REQUIRE(scene.rig.RecordOf(scene.ids[0]) == NetRecordState::Binding);
    REQUIRE(scene.rig.RecordOf(scene.ids[3]) == NetRecordState::Binding);
    const auto tell = [&](const RootRef<RpcEvents>& object, int32 value) noexcept {
        const NetObjectPart* part = server.PartOf(server.FindReference(object.Handle()));
        CHECK(part != nullptr);
        const Span<const NetRpcSchema> rpcs = server.Table().At(part->schema)->Rpcs();
        uint32 number = 0;
        while (rpcs[number].FullName() != StringView("RpcEvents::Tell")) {
            ++number;
        }

        const void* const arguments[] = {&value};
        return server.Rpcs().Submit(object.Handle(), number, arguments, 0).drop;
    };
    CHECK(tell(heard, 7) == NetRpcDrop::None);
    CHECK(tell(remote, 8) == NetRpcDrop::NoRecipient);
    scene.rig.Exchange(4);
    const usize parts = scene.rig.client.replication.PartCount(scene.ids[0]);
    REQUIRE(parts != 0);
    const RpcEvents* mine = scene.rig.client.Get<RpcEvents>(scene.ids[0], parts - 1);
    REQUIRE(mine != nullptr);
    CHECK((mine->log.Size() == 1 && mine->log[0] == 7));
}

// 셀에 놓인 부모는 셀을 올리지 않은 연결에 없다. 묶음이 같아도 함께 보이지 않는다.
TEST(NetServerInterest_StreamedParentsAreNotSeenWithOthers) {
    ReplicationTypes types;
    SpatialLevel scene(types);
    NetServerReplication& server = scene.rig.server.replication;
    RootRef<ReplicatedWriter> root = scene.rig.server.Make<ReplicatedWriter>();
    auto rider = server.Register({.root = root.Handle(), .filter = NetObjectFilter::Spatial},
                                 scene.rig.server.context);
    REQUIRE(rider);
    const uint32 car = scene.ids[0].Index();
    server.Interest().SetRoot(rider.Value().Index(), car);
    server.Interest().SetRoot(scene.ids[1].Index(), car);
    CHECK(!server.IsSeenWith(rider.Value(), scene.ids[0]));
    CHECK(server.IsSeenWith(scene.ids[1], scene.ids[0]));

    // 뿌리를 끝낸 프레임에 자식의 배치를 쓴다.
    server.StopReplication(scene.ids[0], scene.rig.server.context);
    CHECK(!server.IsSeenWith(scene.ids[1], scene.ids[0]));
    CHECK(server.Interest().RootOf(scene.ids[1].Index()) == 0);
}

// 의존한 것의 번호가 도착하면 같은 패스에 간다.
TEST(NetServerInterest_ArrivingNumbersOpenTheDoor) {
    ReplicationTypes types;
    SpatialLevel scene(types);
    scene.rig.server.tickMs = 1.0;
    NetInterest& interest = scene.rig.server.replication.Interest();
    REQUIRE(interest.TryAddDependency(scene.ids[0].Index(), scene.ids[3].Index()));
    (void)scene.rig.Load(1);
    scene.rig.Exchange(1);
    scene.rig.Speak();
    CHECK((interest.Counts().full == 0));
    CHECK(scene.rig.RecordOf(scene.ids[0]) == NetRecordState::Present);
    CHECK(scene.rig.RecordOf(scene.ids[3]) == NetRecordState::Present);
}

// 의존의 원본이나 대상이 번호를 기다리는 동안에는 끌어오지 않는다.
TEST(NetServerInterest_MissingNumbersKeepTheDoorShut) {
    ReplicationTypes types;
    SpatialLevel scene(types);
    NetServerReplication& server = scene.rig.server.replication;
    RootRef<ReplicatedWriter> root = scene.rig.server.Make<ReplicatedWriter>();
    auto target = server.Register({.root = root.Handle(), .filter = NetObjectFilter::Spatial},
                                  scene.rig.server.context);
    REQUIRE(target);
    const uint32 index = target.Value().Index();
    server.Interest().SetRange(index, Range, true);
    server.Interest().SetRoot(index, index);
    CHECK(server.Interest().SetPlace(index, {Away, 0.0, 0.0}, false));
    REQUIRE(server.Interest().TryAddDependency(scene.ids[0].Index(), index));
    (void)scene.rig.Load(1);
    scene.rig.Report();
    while (scene.rig.HearReport()) {
    }

    scene.rig.Speak();
    scene.rig.Speak();
    REQUIRE(scene.rig.RecordOf(scene.ids[0]) == NetRecordState::Binding);
    CHECK(server.Interest().IsNear(scene.rig.connection, scene.ids[0].Index()));
    CHECK(scene.rig.RecordOf(target.Value()) == NetRecordState::None);
    scene.rig.Exchange(4);
    CHECK(scene.rig.RecordOf(scene.ids[0]) == NetRecordState::Present);
    CHECK(scene.rig.RecordOf(target.Value()) == NetRecordState::Present);
}

// 감춰 두던 먼 객체를 Spatial로 바꾼다. 앞의 문을 지나지 못한 연결은 물려받지 않는다.
TEST(NetServerInterest_HiddenObjectsInheritNobody) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    const uint32 connection = scene.bed.Connection();
    auto group = scene.Server().AddGroup("Hidden");
    REQUIRE(group);
    const auto owned = scene.bed.Add({.filter = NetObjectFilter::OwnerOnly, .sync = false});
    const auto grouped = scene.bed.Add({.sync = false});
    REQUIRE(scene.Server().SetObjectGroup(grouped.id, group.Value()));
    scene.Sync(2);
    scene.SetFilter(owned.id, NetObjectFilter::Spatial);
    CHECK(scene.Server().SetAudience(grouped.id, {.filter = NetObjectFilter::Spatial}));
    for (const NetObjectId id : {owned.id, grouped.id}) {
        CHECK((!scene.Has(id) && !scene.Interest().IsNear(connection, id.Index())));
        scene.Place(id, Away);
    }

    scene.Sync(3);
    CHECK(scene.bed.Client().host.spawned == 0);
}

// 끝내는 중인 객체는 그룹에서 빠진 연결에도 마지막 값까지 간다.
TEST(NetServerInterest_StoppedObjectsIgnoreTheGroup) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    const uint32 connection = scene.bed.Connection();
    auto group = scene.Server().AddGroup("Team");
    REQUIRE(group);
    REQUIRE(scene.Server().SetGroupMember(group.Value(), connection, true));
    const auto object = scene.bed.Add();
    REQUIRE(scene.Server().SetObjectGroup(object.id, group.Value()));
    scene.Sync();
    scene.SetFilter(object.id, NetObjectFilter::Spatial); // 다음 판정이 맞출 것으로 적힌다
    scene.Server().StopReplication(object.id, scene.bed.server.context);
    REQUIRE(scene.Server().SetGroupMember(group.Value(), connection, false));
    scene.Sync(4);
    CHECK(scene.bed.Client().host.detached == 1);
    CHECK(scene.bed.Client().host.destroyed == 0);
}

// 세는 할당기다. 실패한 접속이 남긴 것이 없는지 본다.
class CountingAllocator final : public Allocator {
public:
    explicit CountingAllocator(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        auto made = allocator_.Allocate(bytes, alignment, tag);
        live += made ? 1 : 0;
        return made;
    }

    Result<void> Deallocate(void* address) noexcept override {
        live -= address != nullptr ? 1 : 0;
        return allocator_.Deallocate(address);
    }

    int32 live = 0;

private:
    Allocator& allocator_;
};

TEST(NetServerInterest_FailedConnectionsLeaveNothing) {
    ReplicationTypes types;
    CountingAllocator counting(types.allocator);
    NFailAllocator memory(counting);
    ScopedNetAllocatorOverride scope(memory);
    InterestBed scene(types, 1);
    const auto connect = [&]() noexcept { return scene.Server().AddConnection(0); };
    // 배열의 자리는 처음 한 번 늘고 남는다.
    auto warm = connect();
    REQUIRE(warm);
    scene.Server().RemoveConnection(warm.Value());
    const int32 before = counting.live;
    uint32 failures = 0;
    for (usize attempt = 1;; ++attempt) {
        memory.FailOnAttempt(attempt);
        auto added = connect();
        const bool isDone = memory.Attempts() < attempt;
        memory.DisableFailure();
        if (added) {
            scene.Server().RemoveConnection(added.Value());
        }

        CHECK(counting.live == before);
        if (isDone) {
            break;
        }

        CHECK(!added);
        ++failures;
        REQUIRE(attempt < 200);
    }

    CHECK(failures > 5);
}

// 할당 실패마다 접속과 등록은 되거나, 아무것도 바뀌지 않는다.
TEST(NetServerInterest_FailedAllocationsChangeNothing) {
    ReplicationTypes types;
    bool isDone = false;
    uint32 failures = 0;
    for (usize attempt = 1; !isDone; ++attempt) {
        NFailAllocator memory(types.allocator);
        ScopedNetAllocatorOverride scope(memory);
        InterestBed scene(types, 1);
        scene.Sync();
        memory.FailOnAttempt(attempt);
        auto added = scene.Server().AddConnection(0);
        auto root = scene.bed.server.Make<RpcEvents>();
        auto id = scene.Server().Register(
            {.root = root.Handle(), .filter = NetObjectFilter::Spatial}, scene.bed.server.context);
        isDone = memory.Attempts() < attempt;
        memory.DisableFailure();
        failures += added && id ? 0 : 1;
        CHECK((!isDone || (added && id)));
        if (!added) {
            added = scene.Server().AddConnection(0);
            REQUIRE(added);
        }

        CHECK(added.Value() == 2);
        if (!id) {
            id =
                scene.Server().Register({.root = root.Handle(), .filter = NetObjectFilter::Spatial},
                                        scene.bed.server.context);
            REQUIRE(id);
        }

        scene.Place(id.Value(), 0.0);
        const Vec3d views[] = {{0.0, 0.0, 0.0}};
        scene.Interest().SetViews(added.Value(), views);
        scene.Sync();
        CHECK(scene.Has(id.Value()));
        CHECK(scene.Server().RecordState(added.Value(), id.Value()) == NetRecordState::Creating);
        scene.Server().RemoveConnection(added.Value());
        REQUIRE(attempt < 500);
    }

    CHECK(failures > 10);
}

// 이동, 붙임, 소유, 그룹, 필터, 의존, 없애기를 섞고 패킷을 잃는다. 패스마다 범위와 레코드가 맞고,
// 함께 보인다고 한 것은 실제로 함께 있다. 조용해지면 저마다 받아야 할 것만 갖는다.
class RandomInterest {
public:
    static constexpr uint32 Count = 12;
    static constexpr uint32 Clients = 2;

    RandomInterest(ReplicationTypes& types, uint32 seed) noexcept
        : scene_(types, Clients), random_(seed) {
        scene_.bed.server.tickMs = seed % 3 == 0 ? 100.0 : seed % 3 == 1 ? 30.0 : 10.0;
        for (NetGroupId& group : groups_) {
            auto added = scene_.Server().AddGroup(&group == &groups_[0] ? "One" : "Two");
            REQUIRE(added);
            group = added.Value();
        }

        near_.slicePasses = seed % 5 == 0 ? 7 : 1;
        near_.usesDelay = seed % 2 == 0;
        auto name = scene_.bed.server.registry.Names()->TryIntern("Near");
        REQUIRE(name);
        name_ = name.Value();
        CHECK(scene_.Server().AddFilter(name_, near_));
        for (Item& item : items_) {
            Create(item);
        }
    }

    bool Run() noexcept {
        for (uint32 step = 0; step < 300; ++step) {
            for (uint32 change = Below(4); change != 0; --change) {
                Change();
            }

            Follow();
            scene_.bed.Pass();
            if (!Matches()) {
                printf("  step %u\n", step);
                return false;
            }

            Send(30);
        }

        for (Item& item : items_) {
            item.isLost = false;
        }

        // 남은 지연과 막힌 회차까지 풀린다.
        for (uint32 pass = 0; pass < 60; ++pass) {
            Follow();
            scene_.bed.Pass();
            if (!Matches()) {
                printf("  quiet pass %u\n", pass);
                return false;
            }

            Send(0);
        }

        isSettling_ = false;
        return HasConverged();
    }

private:
    struct Item {
        InterestBed::Object object;
        NetObjectFilter filter = NetObjectFilter::Always;
        NetGroupId group{};
        uint32 owner = 0;
        bool keep = false;
        double x = 0.0;
        uint32 parent = Count; // Count면 없다
        bool isLost = false;   // 뿌리를 구하지 못한다
        int32 called = 0;
    };

    uint32 Below(uint32 limit) noexcept {
        return random_.NextUInt32Below(limit);
    }

    uint32 Someone() noexcept {
        const uint32 at = Below(Clients + 1);
        return at == Clients ? 0 : scene_.bed.Connection(at);
    }

    NetGroupId SomeGroup() noexcept {
        const uint32 at = Below(5);
        return at < 2 ? groups_[at] : NetGroupId{};
    }

    NetObjectFilter SomeFilter() noexcept {
        const uint32 at = Below(8);
        return at == 0   ? NetObjectFilter::Always
               : at == 1 ? NetObjectFilter::OwnerOnly
               : at <= 3 ? NetObjectFilter::Custom
                         : NetObjectFilter::Spatial;
    }

    double SomePlace() noexcept {
        constexpr double Places[] = {0.0, 950.0, 1'050.0, 1'200.0, Away / 2.0, Away - 500.0, Away};
        return Places[Below(7)];
    }

    void Create(Item& item) noexcept {
        item = Item{.object = {.root = scene_.bed.server.Make<RpcEvents>()},
                    .filter = SomeFilter(),
                    .owner = Someone(),
                    .keep = Below(4) == 0,
                    .x = SomePlace()};
        item.object.id =
            scene_.bed.Register(item.object.root.Handle(),
                                {.owner = item.owner == 0 ? -1 : static_cast<int32>(item.owner) - 1,
                                 .filter = item.filter,
                                 .keep = item.keep,
                                 .custom = {.name = name_}});
        if (Below(2) == 0) {
            Call(item);
        }
    }

    void Call(Item& item) noexcept {
        scene_.bed.Server(item.object).SendTell(++item.called);
    }

    void Change() noexcept {
        Item& item = items_[Below(Count)];
        const uint32 index = item.object.id.Index();
        NetServerReplication& server = scene_.Server();
        switch (Below(14)) {
        case 0:
        case 1:
        case 2:
            item.x = SomePlace();
            break;
        case 3:
            item.parent = Below(Count);
            break;
        case 4:
            item.parent = Count;
            break;
        case 5:
            item.owner = Someone();
            CHECK(server.SetOwner(item.object.id, item.owner));
            break;
        case 6:
            item.group = SomeGroup();
            CHECK(server.SetObjectGroup(item.object.id, item.group));
            break;
        case 7: {
            const uint32 at = Below(2);
            const uint32 client = Below(Clients);
            isMember_[at][client] = !isMember_[at][client];
            CHECK(server.SetGroupMember(groups_[at], scene_.bed.Connection(client),
                                        isMember_[at][client]));
            break;
        }
        case 8:
            item.filter = SomeFilter();
            item.keep = Below(4) == 0;
            CHECK(server.SetFilter(item.object.id, item.filter, item.keep, name_));
            break;
        case 9:
            item.filter = SomeFilter();
            item.owner = Someone();
            item.group = SomeGroup();
            CHECK(server.SetAudience(item.object.id, {.filter = item.filter,
                                                      .keepWhenOutOfScope = item.keep,
                                                      .owner = item.owner,
                                                      .group = item.group,
                                                      .custom = {.name = name_}}));
            break;
        case 10: {
            const uint32 target = items_[Below(Count)].object.id.Index();
            if (Below(3) == 0) {
                scene_.Interest().RemoveDependency(index, target);
            } else if (target != index) {
                CHECK(scene_.Interest().TryAddDependency(index, target));
            }

            break;
        }
        case 11:
            if (Below(2) == 0) {
                server.Unregister(item.object.id);
            } else {
                server.StopReplication(item.object.id, scene_.bed.server.context);
            }

            Create(item);
            break;
        case 12:
            item.isLost = Below(3) == 0;
            break;
        default:
            scene_.View(Below(Clients), Below(2) == 0 ? 0.0 : Away);
            break;
        }

        scene_.bed.Server(item.object).score = static_cast<int32>(Below(1'000));
        scene_.bed.server.Mark(item.object.root.Handle(), "score");
        Call(items_[Below(Count)]);
    }

    // NetGame이 패스마다 하는 일이다: 묶음과 자리를 넣는다.
    void Follow() noexcept {
        NetInterest& interest = scene_.Interest();
        interest.VisitUngrouped([](uint32) noexcept {});
        for (Item& item : items_) {
            if (item.filter == NetObjectFilter::Custom) {
                // 자리는 사용자 필터가 본다. 다른 것과 묶지 않는다.
                const Vec3d place{item.x, 0.0, 0.0};
                scene_.Server().NotePlace(item.object.id, &place, false);
            }

            if (item.filter != NetObjectFilter::Spatial) {
                continue;
            }

            const uint32 index = item.object.id.Index();
            const Item* parent = item.parent == Count ? nullptr : &items_[item.parent];
            const bool isAttached = parent != nullptr && parent != &item &&
                                    parent->filter == NetObjectFilter::Spatial &&
                                    parent->parent == Count && !parent->isLost;
            interest.SetRange(index, Range, true);
            interest.SetRoot(index, item.isLost  ? 0
                                    : isAttached ? parent->object.id.Index()
                                                 : index);
        }

        interest.VisitNewRoots([](uint32) noexcept {});
        for (Item& item : items_) {
            if (item.filter == NetObjectFilter::Custom) {
                continue;
            }

            const uint32 index = item.object.id.Index();
            CHECK(interest.SetPlace(index, {item.x, 0.0, 0.0}, false));
            interest.NoteMemberMoved(index);
        }

        interest.VisitStale([&](uint32 member, uint32 root) noexcept {
            interest.SetOffset(member, Distance(interest.PlaceOf(member), interest.PlaceOf(root)));
        });
    }

    bool Expects(const Item& item, uint32 at) noexcept {
        const uint32 connection = scene_.bed.Connection(at);
        for (uint32 number = 0; number < 2; ++number) {
            if (item.group == groups_[number] && !isMember_[number][at]) {
                return false;
            }
        }

        // 언제 답이 바뀌는지는 NetServerFilterRandomTests.cpp가 본다. 여기서는 의존과 섞는다.
        const bool isAnswered =
            item.filter == NetObjectFilter::Custom && !isSettling_ &&
            Distance({item.x, 0.0, 0.0}, scene_.Interest().ViewsOf(connection)[0]) <= Range;
        return item.filter == NetObjectFilter::Always || item.owner == connection || isAnswered ||
               (item.filter == NetObjectFilter::Spatial &&
                scene_.Interest().IsNear(connection, item.object.id.Index()));
    }

    bool Matches() noexcept {
        for (uint32 at = 0; at < Clients; ++at) {
            for (const Item& item : items_) {
                CHECK(scene_.Server().MatchesScope(scene_.bed.Connection(at), item.object.id));
                const NetRecordState state = scene_.State(item.object.id, at);
                const bool isLate = isSettling_ && item.filter == NetObjectFilter::Custom;
                if ((!isLate && scene_.Has(item.object.id, at) != Expects(item, at)) ||
                    state == NetRecordState::Binding ||
                    (state == NetRecordState::Paused && !item.keep)) {
                    printf("  client %u, object %u: state %u\n", at, item.object.id.Index(),
                           static_cast<uint32>(state));
                    return false;
                }

                for (const Item& parent : items_) {
                    if (scene_.Server().IsSeenWith(item.object.id, parent.object.id) &&
                        scene_.Has(item.object.id, at) && !scene_.Has(parent.object.id, at)) {
                        printf("  client %u has %u without %u\n", at, item.object.id.Index(),
                               parent.object.id.Index());
                        return false;
                    }
                }

                const RpcEvents* mine = scene_.bed.On(item.object, at);
                for (usize entry = 1; mine != nullptr && entry < mine->log.Size(); ++entry) {
                    if (mine->log[entry] <= mine->log[entry - 1]) {
                        printf("  client %u ran calls of %u out of order\n", at,
                               item.object.id.Index());
                        return false;
                    }
                }
            }
        }

        return true;
    }

    // 결말은 다음 패스 뒤에 오기도 한다.
    void Send(uint32 lossPercent) noexcept {
        for (uint32 at = 0; at < Clients; ++at) {
            for (uint32 number = 0; number < 30; ++number) {
                Flight& flight = flights_[at];
                if (flight.isBusy) {
                    scene_.bed.Resolve(flight.packet, flight.isDelivered, at);
                    flight.isBusy = false;
                }

                scene_.bed.Write(flight.packet, at);
                if (flight.packet.bytes == 0) {
                    break;
                }

                flight.isBusy = true;
                flight.isDelivered = Below(100) >= lossPercent;
                if (flight.isDelivered) {
                    CHECK(scene_.bed.Read(flight.packet, at) == ErrorCode::None);
                }

                if (!flight.packet.more) {
                    break;
                }
            }
        }
    }

    bool HasConverged() noexcept {
        bool isRight = true;
        for (uint32 at = 0; at < Clients; ++at) {
            for (const Item& item : items_) {
                const RpcEvents* mine = scene_.bed.On(item.object, at);
                const bool expected = Expects(item, at);
                const bool isSame =
                    expected
                        ? mine != nullptr && mine->score == scene_.bed.Server(item.object).score
                        : mine == nullptr || item.keep;
                if (!isSame) {
                    printf("  client %u and object %u differ at the end\n", at,
                           item.object.id.Index());
                }

                isRight = isRight && isSame;
            }

            isRight = isRight && scene_.bed.Rpcs().PendingCalls(scene_.bed.Connection(at)) == 0;
        }

        return isRight && scene_.bed.Rpcs().HeldCalls() == 0;
    }

    struct Flight {
        TestPacket packet;
        bool isBusy = false;
        bool isDelivered = false;
    };

    // scene_보다 오래 산다.
    TestFilter near_{TestFilter::Rule::Near};
    Name name_{};
    // 조각과 지연 때문에 Custom의 답이 늦을 수 있는 동안이다.
    bool isSettling_ = true;
    InterestBed scene_;
    RandomStream random_;
    NetGroupId groups_[2];
    bool isMember_[2][Clients]{};
    Item items_[Count];
    Flight flights_[Clients];
};

TEST(NetServerInterest_RandomChangesOverABadLink) {
    ReplicationTypes types;
    for (uint32 seed = 1; seed <= 24; ++seed) {
        auto run = UniquePtr<RandomInterest>::TryMake(types.allocator, types, seed * 7'919);
        REQUIRE(run);
        if (!run.Value()->Run()) {
            printf("  seed %u\n", seed);
            CHECK(false);
        }
    }
}

} // namespace net_server_interest_tests_file
} // namespace rocks::net::test
