#include "NetServerFilterTestSupport.h"
#include "NetServerWhyTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <NetBase/Tests/NetJobWorkers.h>
#include <TestSupport/NFailAllocator.h>

// 연결이 객체를 왜 받거나 받지 않는지를 적는 글이다(Docs/Design/GameNetworking 7.31·7.32절). 까닭
// 하나마다 장면 하나다. 셀 때문인 것은 NetServerCellTests.cpp에, 보내는 쪽은
// NetServerWhySendTests.cpp에 있다.
namespace rocks::net::test {
namespace net_server_why_tests_file {

using namespace server_interest;
using rocks::test::NFailAllocator;
using server_filter::FilterBed;
using server_filter::Rule;
using server_filter::TestFilter;
using Object = InterestBed::Object;

constexpr StringView Judging = "the server is choosing what to send; ask again after this pass\n";

// 거리로 막는 까닭이다. 막는 것이 없어졌는데 아직 판정하지 않은 것도 까닭이 있다.
TEST(NetServerWhy_DistanceIsTold) {
    ReplicationTypes types;
    InterestBed scene(types);
    WhyReader why(types, scene.Server());
    const uint32 here = scene.bed.Connection(0);
    const uint32 there = scene.bed.Connection(1);
    const Object object = scene.bed.Add({.filter = NetObjectFilter::Spatial, .sync = false});
    CHECK(why.Says(object.id, here, "  group root   none yet; it is not judged\n"));
    CHECK(why.Says(object.id, here, "  => out of scope: it has no group root yet\n"));
    scene.Place(object.id, 0.0);
    CHECK(why.Says(object.id, here, "  group root   ", object.id,
                   ", changed; the next pass judges it\n"));
    CHECK(why.Says(object.id, here, "  => out of scope: its distance has not been judged yet\n"));
    scene.Sync(2);
    CHECK(why.Says(object.id, here, "  => in scope: in range\n"));
    CHECK(why.Says(object.id, here,
                   "  distance     ok, limit 1100 cm (1.1 times the radius, "
                   "because it is near already): 0 cm from view 0\n"));
    CHECK(why.Says(object.id, here, ", radius 1000 cm (set by ", object.id, ")\n"));
    CHECK(why.Says(object.id, there,
                   "  distance     too far, limit 1000 cm: 100000 cm from "
                   "view 0\n"));
    CHECK(why.Says(object.id, there,
                   "  => out of scope: too far: 100000 cm from view 0, limit 1000 cm\n"));

    // 가장 가까운 시점의 것을 적는다.
    const Vec3d views[] = {{Away, 0.0, 0.0}, {3'000.0, 0.0, 0.0}, {-5'000.0, 0.0, 0.0}};
    scene.Interest().SetViews(there, views);
    CHECK(why.Says(object.id, there,
                   ": 100000 cm from view 0, 3000 cm from view 1, 5000 cm from view 2\n"));
    CHECK(why.Says(object.id, there, "too far: 3000 cm from view 1, limit 1000 cm\n"));
    scene.Interest().SetViews(there, Span<const Vec3d>());
    CHECK(why.Says(object.id, there, "  distance     too far: this connection looks at nothing\n"));
    CHECK(why.Says(object.id, there,
                   "  => out of scope: too far: this connection looks at nothing\n"));

    // 전체 판정의 차례가 아니면 조금씩 가까이 가도 바로 오지 않는다.
    scene.View(1, 1'200.0);
    scene.Sync();
    scene.bed.server.tickMs = 1.0;
    scene.View(1, 900.0);
    scene.Sync();
    REQUIRE(!scene.Has(object.id, 1));
    CHECK(
        why.Says(object.id, there, "  => out of scope: it comes in at the next full judgement\n"));
    scene.bed.server.tickMs = 100.0;
    scene.Sync();
    CHECK(why.Says(object.id, there, "  => in scope: in range\n"));
}

// 막는 것이 둘이면 둘 다 적는다.
TEST(NetServerWhy_EveryBlockIsTold) {
    ReplicationTypes types;
    FilterBed scene(types);
    WhyReader why(types, scene.Server());
    TestFilter team(Rule::Team);
    scene.Add("Team", team);
    const uint32 here = scene.bed.Connection(0);
    const uint32 there = scene.bed.Connection(1);
    const auto red = scene.Server().AddGroup("Red");
    REQUIRE(red);
    REQUIRE(scene.Server().SetGroupMember(red.Value(), here, true));
    const Object close = scene.Spawn(0.0);
    const Object mine = scene.bed.Add({.filter = NetObjectFilter::OwnerOnly, .sync = false});
    const Object enemy = scene.SpawnCustom("Team", 3);
    const Object open = scene.bed.Add({.sync = false});
    for (const NetObjectId id : {close.id, mine.id, enemy.id, open.id}) {
        REQUIRE(scene.Server().SetObjectGroup(id, red.Value()));
    }

    scene.Sync(2);
    CHECK(why.Says(mine.id, here, "  => out of scope: owner only\n"));
    CHECK(why.Says(mine.id, there, "  => out of scope: owner only; not in group \"Red\"\n"));
    CHECK(why.Says(mine.id, there, "  filter       OwnerOnly\n  owned        no (no owner)\n"));
    CHECK(why.Says(close.id, here, "  group        ok (in \"Red\")\n"));
    CHECK(why.Says(close.id, there, "  group        not a member (\"Red\")\n"));
    CHECK(why.Says(close.id, there,
                   "too far: 100000 cm from view 0, limit 1000 cm; not in group \"Red\"\n"));
    CHECK(why.Says(enemy.id, there, "refused by filter \"Team\"; not in group \"Red\"\n"));
    CHECK(why.Says(open.id, there, "  => out of scope: not in group \"Red\"\n"));
    CHECK(why.Says(open.id, here, "  => in scope: every member of group \"Red\" receives it\n"));

    // 연결을 정하지 않으면 연결마다 한 줄이다.
    const StringView each = why.Why(close.id, 0);
    CHECK((WhyReader::Has(each, "  conn 1: in scope: in range\n") &&
           WhyReader::Has(each, "  conn 2: out of scope: too far: ")));
    CHECK(!each.Contains("  distance"));
    scene.Remove("Team");
}

// 막지 않는 것은 적지 않는다. 그룹만 닫혔으면 무엇이든 까닭은 그것 하나다.
TEST(NetServerWhy_OnlyTheClosedGateIsTold) {
    ReplicationTypes types;
    FilterBed scene(types);
    WhyReader why(types, scene.Server());
    TestFilter team(Rule::Team);
    scene.Add("Team", team);
    scene.SetTeam(0, 3);
    const uint32 here = scene.bed.Connection(0);
    const Object close = scene.Spawn(0.0);
    const Object pawn = scene.Spawn(3.0 * Away, {.owner = 0});
    const Object weapon = scene.Spawn(3.0 * Away);
    scene.Place(weapon.id, 3.0 * Away, pawn.id);
    const Object pinned = scene.Spawn(4.0 * Away);
    const uint32 pins[] = {pinned.id.Index()};
    scene.Interest().SetPins(here, pins);
    const Object source = scene.Spawn(0.0);
    const Object target = scene.Spawn(5.0 * Away);
    REQUIRE(scene.Interest().TryAddDependency(source.id.Index(), target.id.Index()));
    const Object mine =
        scene.bed.Add({.owner = 0, .filter = NetObjectFilter::OwnerOnly, .sync = false});
    const Object ally = scene.SpawnCustom("Team", 3);
    const Object owned = scene.SpawnCustom("Team", 4, 0.0, 0);
    const Object open = scene.bed.Add({.sync = false});
    scene.Sync(2);
    CHECK(why.Says(target.id, here, "  => in scope: brought by ", source.id, "\n"));
    const auto red = scene.Server().AddGroup("Red");
    REQUIRE(red);
    const NetObjectId ids[] = {close.id, pawn.id,  weapon.id, pinned.id, mine.id,
                               ally.id,  owned.id, open.id,   target.id};
    for (const NetObjectId id : ids) {
        CHECK(why.Says(id, here, "  => in scope: "));
        REQUIRE(scene.Server().SetObjectGroup(id, red.Value()));
    }

    for (uint32 pass = 0; pass < 6; ++pass) {
        for (const NetObjectId id : ids) {
            CHECK(why.Says(id, here, "  => out of scope: not in group \"Red\"\n"));
        }

        scene.Sync();
    }

    // 끌어오려는 것이 있으면 문만 열면 된다.
    StringBuilder<> depends(types.allocator);
    CHECK(depends.TryAppendFormat("  depends      #{}.{} would bring it, but #{}.{} is not open to "
                                  "this connection\n",
                                  source.id.Index(), source.id.Generation(), target.id.Index(),
                                  target.id.Generation()));
    CHECK(why.Says(target.id, here, depends.View()));
    REQUIRE(scene.Server().SetGroupMember(red.Value(), here, true));
    scene.Sync();
    CHECK(why.Says(target.id, here, "  => in scope: brought by ", source.id, "\n"));
    scene.Remove("Team");
    scene.Sync();
}

// 묶음의 다른 구성원을 끌어오려다 그 문에 막혔으면 이것은 여전히 멀다.
TEST(NetServerWhy_ShutMembersDoNotBringTheRest) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    WhyReader why(types, scene.Server());
    const uint32 here = scene.bed.Connection(0);
    const auto red = scene.Server().AddGroup("Red");
    REQUIRE(red);
    const Object source = scene.Spawn(0.0);
    const Object car = scene.Spawn(5.0 * Away);
    const Object rider = scene.Spawn(5.0 * Away);
    scene.Place(rider.id, 5.0 * Away, car.id);
    REQUIRE(scene.Server().SetObjectGroup(rider.id, red.Value()));
    REQUIRE(scene.Interest().TryAddDependency(source.id.Index(), rider.id.Index()));
    scene.Sync(2);
    CHECK(why.Says(car.id, here, "  => out of scope: too far: "));
    CHECK(why.Says(car.id, here, " would bring it, but ", rider.id,
                   " is not open to this connection\n"));
    CHECK(why.Says(rider.id, here, "  => out of scope: not in group \"Red\"\n"));

    // 둘 다 막혔으면 물은 것의 의존을 적는다. 다른 구성원의 것을 적으면 멀기도 하다고 한다.
    REQUIRE(scene.Server().SetObjectGroup(car.id, red.Value()));
    REQUIRE(scene.Interest().TryAddDependency(source.id.Index(), car.id.Index()));
    for (uint32 pass = 0; pass < 2; ++pass) {
        CHECK(why.Says(car.id, here, "  => out of scope: not in group \"Red\"\n"));
        CHECK(why.Says(rider.id, here, "  => out of scope: not in group \"Red\"\n"));
        scene.Sync();
    }
}

// 판정을 기다리는 동안에도 막는 것만 적는다. 소유한 것은 거리를 기다리지 않는다.
TEST(NetServerWhy_WaitingForTheJudgementIsTold) {
    ReplicationTypes types;
    InterestBed scene(types);
    WhyReader why(types, scene.Server());
    const uint32 here = scene.bed.Connection(0);
    const uint32 there = scene.bed.Connection(1);
    const auto red = scene.Server().AddGroup("Red");
    REQUIRE(red);
    const Object mine = scene.Spawn(3.0 * Away, {.owner = 0});
    REQUIRE(scene.Server().SetObjectGroup(mine.id, red.Value()));
    CHECK(why.Says(mine.id, here, "  => out of scope: not in group \"Red\"\n"));
    const Object source = scene.Spawn(0.0);
    const Object distant = scene.Spawn(5.0 * Away);
    scene.Sync(2);
    CHECK(why.Says(distant.id, here, "  => out of scope: too far: "));
    // 멀던 것의 반경이 바뀌었다. 앞의 거리로 말하지 않는다.
    scene.Interest().SetRange(distant.id.Index(), 2.0 * Range, true);
    CHECK(why.Says(distant.id, here, "  => out of scope: its distance has not been judged yet\n"));
    scene.Sync();
    // 끌어오는 것이 생겼으면 멀다는 것은 까닭이 아니다.
    REQUIRE(scene.Interest().TryAddDependency(source.id.Index(), distant.id.Index()));
    CHECK(
        why.Says(distant.id, here, "  => out of scope: it comes in at the next full judgement\n"));
    // 그룹이 막으면 다음 판정에도 들지 않는다.
    REQUIRE(scene.Server().SetObjectGroup(distant.id, red.Value()));
    CHECK(why.Says(distant.id, here, "  => out of scope: not in group \"Red\"\n"));
    REQUIRE(scene.Server().SetObjectGroup(distant.id, NetGroupId{}));
    scene.Sync();
    CHECK(why.Says(distant.id, here, "  => in scope: brought by ", source.id, "\n"));

    // 모두 받던 것을 거리로 거르기 시작했다. 멀면 떠남 지연을 이제부터 센다.
    const Object open = scene.bed.Add({.sync = false});
    scene.Sync(10);
    scene.SetFilter(open.id, NetObjectFilter::Spatial);
    scene.Place(open.id, 0.0);
    CHECK(why.Says(open.id, there, "  => in scope: kept by the leave delay, 200 ms left\n"));
    scene.Sync();
    CHECK(why.Says(open.id, there, "  => in scope: kept by the leave delay, 200 ms left\n"));
    scene.Sync(2);
    CHECK(why.Says(open.id, there, "  => out of scope: too far: "));
}

// 시점이 막 옮겨 가까워졌다. 그룹이 막는 것은 다음 판정에도 들지 않으므로 곧 든다고 하지 않는다.
TEST(NetServerWhy_ShutObjectsAreNotAboutToComeIn) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    WhyReader why(types, scene.Server());
    const uint32 here = scene.bed.Connection();
    const auto red = scene.Server().AddGroup("Red");
    REQUIRE(red);
    const Object open = scene.Spawn(Away);
    const Object shut = scene.Spawn(Away);
    REQUIRE(scene.Server().SetObjectGroup(shut.id, red.Value()));
    scene.Sync(2);
    scene.View(0, Away);
    CHECK(why.Says(open.id, here, "  => out of scope: it comes in at the next full judgement\n"));
    CHECK(why.Says(shut.id, here, "  => out of scope: not in group \"Red\"\n"));
    scene.Sync();
    CHECK(why.Says(open.id, here, "  => in scope: in range\n"));
    CHECK(why.Says(shut.id, here, "  => out of scope: not in group \"Red\"\n"));
}

// 첫 판정 앞의 연결은 옆에 있는 것도 아직 받지 않는다.
TEST(NetServerWhy_NewConnectionsAreNotJudged) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    WhyReader why(types, scene.Server());
    const Object object = scene.Spawn(0.0);
    scene.Sync(2);
    auto late = scene.Server().AddConnection(0);
    REQUIRE(late);
    const Vec3d views[] = {{0.0, 0.0, 0.0}};
    scene.Interest().SetViews(late.Value(), views);
    CHECK(why.Says(object.id, late.Value(),
                   "  => out of scope: its distance has not been judged yet\n"));
    scene.Sync();
    CHECK(why.Says(object.id, late.Value(), "  => in scope: in range\n"));
    CHECK(why.Says(object.id, late.Value(), "  recent       not among the last 0 changes\n"));
}

// 첫 판정 앞의 연결은 필터에 아직 묻지 않았다. 거절한 것이 아니다. 줄을 세운 적도 없다.
TEST(NetServerWhy_NewConnectionsAreNotAsked) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    WhyReader why(types, scene.Server());
    const TestFilter team(Rule::Team);
    scene.Add("Team", team);
    const Object object = scene.SpawnCustom("Team", 3);
    scene.Sync(2);
    auto late = scene.Server().AddConnection(0);
    REQUIRE(late);
    CHECK(why.Says(object.id, late.Value(), "  filter       Custom \"Team\": not asked yet\n"));
    CHECK(why.Says(object.id, late.Value(),
                   "  => out of scope: its filter has not been asked yet\n"));
    scene.Sync();
    CHECK(why.Says(object.id, late.Value(), "  => out of scope: refused by filter \"Team\"\n"));
    const Object always = scene.bed.Add({.sync = false});
    CHECK(why.Says(always.id, late.Value(),
                   "  connection   has not ordered its updates since it joined; nothing could go "
                   "since, look at net.conn\n"));
    scene.Remove("Team");
    scene.Sync();
}

// 거리로 가깝게 하는 까닭이다.
TEST(NetServerWhy_NearReasonsAreTold) {
    ReplicationTypes types;
    InterestBed scene(types);
    WhyReader why(types, scene.Server());
    NetInterest& interest = scene.Interest();
    const uint32 here = scene.bed.Connection(0);
    const uint32 there = scene.bed.Connection(1);
    const Object pawn = scene.Spawn(3.0 * Away, {.owner = 0});
    const Object weapon = scene.Spawn(3.0 * Away);
    scene.Place(weapon.id, 3.0 * Away, pawn.id);
    const Object pinned = scene.Spawn(4.0 * Away);
    const uint32 pins[] = {pinned.id.Index()};
    interest.SetPins(here, pins);
    const Object source = scene.Spawn(0.0);
    const Object target = scene.Spawn(5.0 * Away);
    const Object rider = scene.Spawn(5.0 * Away);
    scene.Place(rider.id, 5.0 * Away, target.id);
    REQUIRE(interest.TryAddDependency(source.id.Index(), rider.id.Index()));
    const Object lost = scene.bed.Add({.filter = NetObjectFilter::Spatial, .sync = false});
    interest.SetRange(lost.id.Index(), Range, true);
    interest.SetRoot(lost.id.Index(), lost.id.Index());
    scene.Sync(2);

    CHECK(why.Says(pawn.id, here, "  => in scope: owned\n"));
    CHECK(why.Says(pawn.id, here, "  owned        yes\n"));
    CHECK(why.Says(pawn.id, there, "  owned        no (owner 1)\n"));
    CHECK(why.Says(weapon.id, here, "  => in scope: it owns ", pawn.id, " of the same group\n"));
    CHECK(why.Says(weapon.id, there, "  => out of scope: too far: "));
    CHECK(why.Says(pinned.id, here, "  => in scope: pinned as ", pinned.id, "\n"));
    CHECK(why.Says(pinned.id, here, "  pinned       yes (", pinned.id, ")\n"));
    CHECK(why.Says(pinned.id, there, "  pinned       no\n"));
    CHECK(why.Says(source.id, here, "  depends      nothing in scope brings it\n"));
    CHECK(why.Says(rider.id, here, "  depends      brought by ", source.id, "\n"));
    CHECK(why.Says(target.id, here, " through ", rider.id, "\n"));
    CHECK(why.Says(target.id, here, "  => in scope: brought by ", source.id, "\n"));
    CHECK(why.Says(target.id, there, "  => out of scope: too far: "));
    for (const uint32 connection : {here, there}) {
        CHECK(why.Says(lost.id, connection, "  => in scope: its place is not known\n"));
        CHECK(why.Says(lost.id, connection, "  distance     ok (not measured)\n"));
        CHECK(why.Says(lost.id, connection, ", its place is not known, so it is near everyone\n"));
    }

    // 묶음의 반경은 가장 멀리 미치는 구성원이 정한다.
    interest.SetRange(rider.id.Index(), 7'000.0, true);
    CHECK(why.Says(target.id, here,
                   "  => in scope: received so far; the next pass judges it again\n"));
    scene.Sync();
    CHECK(why.Says(target.id, here, ", radius 7000 cm (set by ", rider.id, ")\n"));
}

// 멀어진 것이 남는 까닭과 남은 시간이다. 시점이 옮겨 갔는데 아직 판정하지 않은 것도 있다.
TEST(NetServerWhy_LeavingIsTold) {
    ReplicationTypes types;
    InterestBed scene(types);
    WhyReader why(types, scene.Server());
    const uint32 here = scene.bed.Connection(0);
    const Object object = scene.Spawn(0.0);
    scene.Sync(2);
    scene.View(0, 50.0 * Range);
    CHECK(why.Says(object.id, here,
                   "  => in scope: near when it was judged last, but not any more: too far: 50000 "
                   "cm from view 0, limit 1100 cm\n"));
    CHECK(why.Says(object.id, here, "  recent       not among the last 0 changes\n"));
    scene.Sync();
    CHECK(why.Says(object.id, here, "  => in scope: kept by the leave delay, 200 ms left\n"));
    scene.View(0, 0.0);
    CHECK(why.Says(object.id, here,
                   "  => in scope: kept by the leave delay, 200 ms left, but it would stay if it "
                   "were judged now\n"));
    scene.View(0, 50.0 * Range);
    scene.Sync();
    CHECK(why.Says(object.id, here, "  => in scope: kept by the leave delay, 100 ms left\n"));
    scene.Sync();
    CHECK(why.Says(object.id, here,
                   "  => out of scope: too far: 50000 cm from view 0, limit "
                   "1000 cm\n"));
    CHECK(why.Says(object.id, here,
                   "  recent       left 0 passes ago: judged by distance, "
                   "owner, pins and dependencies\n"));
    scene.Sync(3);
    CHECK(why.Says(object.id, here, "  recent       left 3 passes ago: "));
    scene.View(0, 0.0);
    scene.Sync();
    CHECK(why.Says(object.id, here, "  recent       entered 0 passes ago: "));
}

// 그룹이 막는 동안 멀어졌다. 떠남 지연 때문에 아직 가까운 것으로 남아 있어도 멀다고 적는다.
TEST(NetServerWhy_LeavingBehindAClosedGroupIsFar) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    WhyReader why(types, scene.Server());
    const uint32 here = scene.bed.Connection(0);
    const auto red = scene.Server().AddGroup("Red");
    REQUIRE(red);
    const Object object = scene.Spawn(0.0);
    scene.Sync(2);
    REQUIRE(scene.Server().SetObjectGroup(object.id, red.Value()));
    CHECK(why.Says(object.id, here, "  => out of scope: not in group \"Red\"\n"));
    scene.View(0, 50.0 * Range);
    for (uint32 pass = 0; pass < 4; ++pass) {
        CHECK(why.Says(object.id, here, "  => out of scope: too far: 50000 cm from view 0, "));
        CHECK(why.Says(object.id, here, " cm; not in group \"Red\"\n"));
        scene.Sync();
    }
}

// 필터의 답이다. 저장한 것을 쓰고 다시 묻지 않는다.
TEST(NetServerWhy_FiltersAreTold) {
    ReplicationTypes types;
    FilterBed scene(types);
    WhyReader why(types, scene.Server());
    TestFilter team(Rule::Team, 1, true);
    const uint32 here = scene.bed.Connection(0);
    const uint32 there = scene.bed.Connection(1);
    scene.SetTeam(0, 3);
    scene.SetTeam(1, 4);
    const Object owned = scene.Make("Team", 3, 1);
    const Object member = scene.Make("Team", 3);
    CHECK(scene.Server().FollowJudgement(member.id, owned.id));
    CHECK(why.Says(member.id, here, "  filter       Custom \"Team\": not registered\n"));
    CHECK(why.Says(member.id, here, "  => out of scope: no filter is registered as \"Team\"\n"));
    CHECK(why.Says(owned.id, there, "  => in scope: owned\n"));
    scene.Add("Team", team);
    CHECK(why.Says(owned.id, here, "  filter       Custom \"Team\": not asked yet\n"));
    CHECK(why.Says(owned.id, here, "  => out of scope: its filter has not been asked yet\n"));
    scene.Sync();
    CHECK(why.Says(owned.id, here, "  filter       Custom \"Team\": waits for its place\n"));
    CHECK(why.Says(owned.id, here, "  => out of scope: its filter waits for its place\n"));
    scene.Put(owned.id, 0.0);
    scene.Sync();
    const uint32 asked = team.asked;
    CHECK(why.Says(owned.id, here, "\"Team\": allowed, asked again in 1 pass\n"));
    CHECK(why.Says(owned.id, here, "  => in scope: allowed by filter \"Team\"\n"));
    CHECK(why.Says(member.id, here, "  filter       Custom \"Team\" with the answer of ", owned.id,
                   ": allowed, asked again in 1 pass\n"));
    CHECK(why.Says(member.id, there, ": refused, asked again in 1 pass\n"));
    CHECK(why.Says(member.id, there, "  => out of scope: refused by filter \"Team\"\n"));
    CHECK(team.asked == asked);

    // 값이 바뀐 것은 다음 답까지 받던 연결이 그대로 받는다.
    scene.SetData(owned.id, 4);
    CHECK(why.Says(owned.id, here, "\"Team\": not asked yet; received so far\n"));
    CHECK(why.Says(owned.id, here,
                   "  => in scope: received so far; the next pass judges it again\n"));
    scene.Sync();
    CHECK(why.Says(owned.id, here,
                   "\"Team\": refused, but kept by the leave delay, 200 ms left, asked again"));
    CHECK(why.Says(owned.id, here, "  => in scope: kept by the leave delay, 200 ms left\n"));
    scene.Sync(2);
    CHECK(why.Says(owned.id, here, "  => out of scope: refused by filter \"Team\"\n"));
    CHECK(why.Says(owned.id, here, "  recent       left 0 passes ago: its filter answered\n"));
    scene.Remove("Team");
    scene.Sync();
}

// 다시 물을 때까지의 패스 수가 정말 그만큼이다. 답을 빌리는 것은 빌려 준 것의 차례다.
TEST(NetServerWhy_NextQuestionIsTold) {
    ReplicationTypes types;
    constexpr uint32 Slices = 5;
    FilterBed scene(types, 1);
    WhyReader why(types, scene.Server());
    TestFilter team(Rule::Team, Slices);
    scene.Add("Team", team);
    scene.SetTeam(0, 3);
    const uint32 here = scene.bed.Connection();
    const Object object = scene.SpawnCustom("Team", 3);
    const Object member = scene.SpawnCustom("Team", 3);
    CHECK(scene.Server().FollowJudgement(member.id, object.id));
    scene.Sync(2);
    const auto left = [&](NetObjectId id) noexcept {
        const StringView text = why.Why(id, here);
        uint32 found = 0;
        for (uint32 passes = 1; passes <= Slices; ++passes) {
            StringBuilder<> expected(types.allocator);
            CHECK(expected.TryAppendFormat(", asked again in {} {}\n", passes,
                                           passes == 1 ? "pass" : "passes"));
            found = text.Contains(expected.View()) ? passes : found;
        }

        return found;
    };
    uint32 questions = 0;
    for (uint32 pass = 0; pass < 3 * Slices; ++pass) {
        const uint32 before = team.asked;
        const uint32 expected = left(object.id);
        CHECK((expected != 0 && left(member.id) == expected));
        scene.Sync();
        CHECK(team.asked == before + (expected == 1 ? 1 : 0));
        questions += team.asked - before;
    }

    CHECK(questions == 3);
    scene.Remove("Team");
    scene.Sync();
}

// 끝난 객체다. 가졌던 연결에만 끝이 간다.
TEST(NetServerWhy_EndingObjectsAreTold) {
    ReplicationTypes types;
    InterestBed scene(types);
    WhyReader why(types, scene.Server());
    const uint32 here = scene.bed.Connection(0);
    const uint32 there = scene.bed.Connection(1);
    const Object gone = scene.Spawn(0.0);
    const Object stopped = scene.Spawn(0.0);
    scene.Sync(2);
    scene.Server().Unregister(gone.id);
    ++scene.bed.Server(stopped).score;
    scene.bed.server.Mark(stopped.root.Handle(), "score");
    scene.Server().StopReplication(stopped.id, scene.bed.server.context);
    for (const uint32 connection : {0u, here, there}) {
        CHECK(
            why.Says(gone.id, connection, "  ended: only the connections that had it are told\n"));
        CHECK(why.Says(stopped.id, connection,
                       "  ending: only the connections that had it get its last values and its "
                       "end\n"));
        CHECK(!why.Why(gone.id, connection).Contains("scope"));
        CHECK(!why.Why(stopped.id, connection).Contains("scope"));
    }

    CHECK(why.Says(gone.id, here, "  record       Destroying, "));
    CHECK(why.Says(gone.id, here, "  queue        Destroy, waited 0 passes"));
    CHECK(why.Says(gone.id, there, "  record       None\n"));
    CHECK(why.Says(stopped.id, here, "  record       Present, "));
    TestPacket packet;
    scene.bed.Pass();
    scene.bed.Write(packet);
    CHECK(
        why.Says(gone.id, here, "  queue        waits to hear whether its start or end arrived\n"));
    CHECK(scene.bed.Read(packet) == ErrorCode::None);
    scene.bed.Resolve(packet, true);
    scene.Sync(2);
    StringBuilder<> text(types.allocator);
    CHECK(scene.Server().DescribeWhy(gone.id, {}, text).Error() == ErrorCode::NotFound);
    CHECK(scene.Server().DescribeWhy(stopped.id, {}, text).Error() == ErrorCode::NotFound);
    CHECK(scene.Server().DescribeWhy({}, {}, text).Error() == ErrorCode::NotFound);
    CHECK(scene.Server().DescribeScope({}, text).Error() == ErrorCode::NotFound);
    CHECK(scene.Server().DescribeScope({.connection = 9}, text).Error() == ErrorCode::NotFound);
    const Object last = scene.Spawn(0.0);
    CHECK(scene.Server().DescribeWhy(last.id, {.connection = 9}, text).Error() ==
          ErrorCode::NotFound);
    CHECK(text.View().IsEmpty());
}

// 앞에 이 번호를 쓰던 것의 자리와 반경을 읽지 않는다.
TEST(NetServerWhy_ReusedNumbersStartClean) {
    ReplicationTypes types;
    InterestBed scene(types, 1, {.maxObjects = 2});
    WhyReader why(types, scene.Server());
    const uint32 here = scene.bed.Connection();
    const Object first = scene.Spawn(500.0);
    scene.Sync(2);
    CHECK(why.Says(first.id, here, "500 cm from view 0"));
    scene.Server().Unregister(first.id);
    scene.Sync(3);
    const Object next = scene.bed.Add({.filter = NetObjectFilter::Spatial, .sync = false});
    REQUIRE(next.id.Index() == first.id.Index());
    CHECK(!why.Why(next.id, here).Contains("cm from"));
    CHECK(why.Says(next.id, here, "it has no group root yet"));
    scene.Interest().SetRange(next.id.Index(), 3.0 * Range, true);
    scene.Interest().SetRoot(next.id.Index(), next.id.Index());
    CHECK(!why.Why(next.id, here).Contains(" cm"));
    CHECK(why.Says(next.id, here, "its distance has not been judged yet"));
    CHECK(!why.Grid().Contains("radius up to"));
}

// 레코드가 범위와 어긋난 것은 엔진의 잘못이다. 판정만 하고 반영하지 않아 어긋나게 한다.
class OpenGates final : public NetInterestGates {
public:
    bool IsOpen(uint32, uint32) const noexcept override {
        return true;
    }

    bool HasCells(uint32, uint32, bool) const noexcept override {
        return true;
    }
};

TEST(NetServerWhy_MismatchesAreTold) {
    ReplicationTypes types;
    InterestBed scene(types);
    WhyReader why(types, scene.Server());
    scene.Interest().SetSettings({.leaveDelayMs = 0});
    const Object object = scene.Spawn(0.0);
    scene.Sync(2);
    scene.Place(object.id, Away);
    CHECK(!why.Why(object.id, 0).Contains("BUG"));
    scene.Interest().Judge({.nowMs = 1'000'000, .tickMs = 100.0}, OpenGates());
    for (uint32 at = 0; at < 2; ++at) {
        const uint32 connection = scene.bed.Connection(at);
        CHECK(why.Says(object.id, connection, " BUG: the record does not match\n"));
        CHECK(WhyReader::Has(why.Scope(connection), "  BUG: 1 records do not match\n"));
    }

    scene.Sync(2);
    CHECK(!why.Why(object.id, 0).Contains("BUG"));
}

// 게임이 판정 도중에 물으면 답하지 않는다. 필터와 우선순위와 보내는 쪽이 모두 그렇다.
struct Asker {
    // 여덟을 모두 묻고, 모두 판정하는 중이라고 했는지 적는다.
    void Ask() const noexcept {
        ++asked;
        for (uint32 which = 0; which < 8; ++which) {
            StringBuilder<> text(*allocator);
            const auto told = which == 0   ? server->DescribeWhy(id, {.connection = 1}, text)
                              : which == 1 ? server->DescribeScope({.connection = 1}, text)
                              : which == 2 ? server->DescribeGrid({}, text)
                              : which == 3 ? server->DescribeFilters(text)
                              : which == 4 ? server->DescribeObject(id, {}, {}, text)
                              : which == 5 ? server->DescribeState(1, 1, text)
                              : which == 6 ? server->DescribeInitialSync(1, text)
                                           : server->DescribeTraffic({}, 1, text);
            isRefused = isRefused && told && text.View() == Judging;
        }
    }

    Allocator* allocator = nullptr;
    NetServerReplication* server = nullptr;
    NetObjectId id{};
    mutable uint32 asked = 0;
    mutable bool isRefused = true;
};

class AskingFilter final : public NetFilter {
public:
    bool Allows(const NetFilterConnection&, const NetFilterObject&) const noexcept override {
        asker.Ask();
        return true;
    }

    Asker asker;
};

class AskingPrioritizer final : public NetPrioritizer {
public:
    double Weigh(const NetFilterConnection&,
                 const NetPriorityObject& object) const noexcept override {
        asker.Ask();
        return object.engineWeight;
    }

    Asker asker;
};

TEST(NetServerWhy_NothingIsToldWhileJudging) {
    ReplicationTypes types;
    FilterBed scene(types, 1);
    AskingFilter filter;
    AskingPrioritizer prioritizer;
    scene.Add("Asks", filter);
    scene.Server().SetPrioritizer(&prioritizer);
    const Object object = scene.SpawnCustom("Asks");
    const Asker asker{.allocator = &types.allocator, .server = &scene.Server(), .id = object.id};
    filter.asker = asker;
    prioritizer.asker = asker;
    scene.Sync(2);
    CHECK((filter.asker.asked != 0 && filter.asker.isRefused));
    CHECK((prioritizer.asker.asked != 0 && prioritizer.asker.isRefused));
    CHECK((scene.Has(object.id) && scene.Spawned() == 1));
    scene.Server().SetPrioritizer(nullptr);
    scene.Remove("Asks");
    scene.Sync();
}

// 범위의 요약이다. 타입과 까닭마다 세고 최근 것을 적는다.
TEST(NetServerWhy_ScopeIsSummed) {
    ReplicationTypes types;
    FilterBed scene(types);
    WhyReader why(types, scene.Server());
    TestFilter team(Rule::Team);
    scene.Add("Team", team);
    const uint32 here = scene.bed.Connection(0);
    CHECK(WhyReader::Has(why.Scope(here), ": 0 of 0 objects are in scope\n0 are out of scope\n"
                                          "nothing waits to be sent\n"
                                          "nothing came in or left since it joined\n"));
    const Object moving = scene.Spawn(0.0);
    const Object close = scene.Spawn(10.0);
    const Object always = scene.bed.Add({.sync = false});
    const Object mine = scene.Spawn(Away, {.owner = 0});
    const Object hidden = scene.bed.Add({.filter = NetObjectFilter::OwnerOnly, .sync = false});
    const Object enemy = scene.SpawnCustom("Team", 3);
    REQUIRE((!moving.id.IsNull() && !close.id.IsNull() && !always.id.IsNull() &&
             !mine.id.IsNull() && !hidden.id.IsNull() && !enemy.id.IsNull()));
    const auto red = scene.Server().AddGroup("Red");
    REQUIRE(red);
    REQUIRE(scene.Server().SetObjectGroup(hidden.id, red.Value()));
    scene.bed.Pass();
    const StringView waiting = why.Scope(here);
    CHECK(WhyReader::Has(waiting, "waiting longest to be sent:\n  #"));
    CHECK(WhyReader::Has(waiting, ": 0 passes, sent every 1 (its start)\n"));
    scene.Sync(2);
    const StringView text = why.Scope(here);
    CHECK(WhyReader::Has(text, ": 4 of 6 objects are in scope\n"));
    CHECK(WhyReader::Has(text, "RpcEvents: 1 always, 1 owned, 2 near\n"));
    CHECK(WhyReader::Has(text, "2 are out of scope; one with two reasons counts in both:\n"
                               "  1 owner only\n  1 refused by a filter\n  1 not in the group\n"));
    CHECK(WhyReader::Has(text, "nothing waits to be sent\n"));

    // 새것부터 적는다. 없어진 것은 번호만 남는다.
    scene.Place(moving.id, Away);
    scene.Sync(3);
    scene.Place(moving.id, 0.0);
    scene.Sync();
    StringBuilder<> last(types.allocator);
    CHECK(last.TryAppendFormat("last changes:\n  #{}.{} ", moving.id.Index(),
                               moving.id.Generation()));
    CHECK(WhyReader::Has(why.Scope(here), last.View()));
    CHECK(WhyReader::Has(why.Scope(here), " entered 0 passes ago: "));
    CHECK(WhyReader::Has(why.Scope(here), " left 1 passes ago: "));
    scene.Server().Unregister(moving.id);
    scene.Sync(2);
    CHECK(WhyReader::Has(why.Scope(here), last.View()));
    CHECK(WhyReader::Has(why.Scope(here), " (gone) entered 2 passes ago: "));
    scene.Remove("Team");
    scene.Sync();
}

// 격자의 요약이다. 붐비는 칸과 넓은 타입, 자리를 모르는 것을 적는다.
TEST(NetServerWhy_GridIsSummed) {
    ReplicationTypes types;
    InterestBed scene(types);
    WhyReader why(types, scene.Server());
    CHECK(WhyReader::Has(why.Grid(), "0 groups have a place "));
    Array<Object> objects(types.allocator);
    for (uint32 number = 0; number < 12; ++number) {
        CHECK(objects.TryPushBack(scene.Spawn(number < 3 ? 100.0 : 50.0 * Range)));
    }

    scene.Place(objects[1].id, 100.0, objects[0].id);
    const Object huge = scene.Spawn(0.0);
    scene.Interest().SetRange(huge.id.Index(), 1.0e12, true);
    const Object lost = scene.bed.Add({.filter = NetObjectFilter::Spatial, .sync = false});
    scene.Interest().SetRoot(lost.id.Index(), lost.id.Index());
    const Object loose = scene.bed.Add({.filter = NetObjectFilter::Spatial, .sync = false});
    scene.Sync(2);
    const StringView text = why.Grid();
    CHECK(WhyReader::Has(text, "12 groups have a place "));
    CHECK(WhyReader::Has(text, ": 11 groups in 2 cells, at most 9 in one\n"));
    CHECK(WhyReader::Has(text, ": 1 groups in 1 cells, at most 1 in one\n"));
    CHECK(
        WhyReader::Has(text, "fullest cells:\n  layer 6 around (50625, 625): 9 groups, one is #"));
    CHECK(WhyReader::Has(text, "widest classes:\n"));
    CHECK(WhyReader::Has(text, ": sets the radius of 12 groups, up to "));
    CHECK(!text.Contains("are placed in the next pass"));
    CHECK(WhyReader::Has(text, "1 groups have no known place and are near everyone: #"));
    CHECK(WhyReader::Has(text, "1 objects have no group root yet and are not judged: #"));
    CHECK(WhyReader::Has(text, "1 groups had their radius cut to fit the largest cell\n"));
    CHECK(WhyReader::Has(text, "  conn 1: view 0 looks through "));
    CHECK((!lost.id.IsNull() && !loose.id.IsNull()));
    scene.Interest().SetViews(scene.bed.Connection(1), Span<const Vec3d>());
    CHECK(WhyReader::Has(why.Grid(), "  conn 2: looks at nothing\n"));
}

// 반경을 넓힌 것이 뿌리에 붙은 부속이면 부속의 타입을 적는다. 아직 넣지 않은 묶음도 센다.
TEST(NetServerWhy_TheWidestMemberIsNamed) {
    ReplicationTypes types;
    InterestBed scene(types, 1);
    WhyReader why(types, scene.Server());
    const Object car = scene.Spawn(0.0);
    const auto tower = scene.bed.server.Make<reflection_fixture::ReplicatedBulk>();
    const NetObjectId part =
        scene.bed.Register(tower.Handle(), {.filter = NetObjectFilter::Spatial, .sync = false});
    scene.Place(part, 0.0, car.id);
    scene.Interest().SetRange(part.Index(), 50'000.0, true);
    CHECK(WhyReader::Has(why.Grid(), "0 groups have a place "));
    CHECK(WhyReader::Has(why.Grid(), "1 groups are placed in the next pass\n"));
    scene.Sync(2);
    CHECK(WhyReader::Has(why.Grid(),
                         "ReplicatedBulk: sets the radius of 1 groups, up to 50000 cm\n"));
    CHECK(!why.Grid().Contains("RpcEvents: sets"));
    CHECK(!why.Grid().Contains("are placed in the next pass"));
}

// 필터마다 물은 수가 부른 수와 같다.
TEST(NetServerWhy_FilterQuestionsAreCounted) {
    ReplicationTypes types;
    NetJobWorkers workers(3);
    NetJobRunner judges;
    judges.SetWorkers(&workers.scheduler);
    FilterBed scene(types, 1); // 아무것도 묻지 않는 패스가 있다
    WhyReader why(types, scene.Server());
    CHECK(why.Filters() == "no filter is registered and no actor asks for one\n");
    TestFilter team(Rule::Team, 3, true);
    const Object first = scene.SpawnCustom("Team", 3);
    const Object second = scene.SpawnCustom("Team", 4);
    const Object other = scene.SpawnCustom("Other");
    REQUIRE((!first.id.IsNull() && !second.id.IsNull() && !other.id.IsNull()));
    CHECK(WhyReader::Has(why.Filters(), "  \"Team\": 2 objects, not registered, so only their "
                                        "owners receive them\n"));
    scene.Add("Team", team);
    for (uint32 pass = 0; pass < 200; ++pass) {
        // worker마다 센 것을 더한다. 어느 worker가 세었든 같다.
        judges.SetShuffled(pass, 1 + pass % 4);
        scene.bed.server.judges = pass % 3 == 0 ? nullptr : &judges;
        if (pass % 3 == 2) {
            judges.SetParallel();
        }

        const uint32 before = team.asked;
        scene.Sync();
        StringBuilder<> expected(types.allocator);
        CHECK(expected.TryAppendFormat("  \"Team\": 2 objects, asked again every 3 passes with "
                                       "the leave delay; {} questions, {} in the last pass",
                                       team.asked, team.asked - before));
        CHECK(WhyReader::Has(why.Filters(), expected.View()));
    }

    CHECK(WhyReader::Has(why.Filters(), " ns for one\n"));
    CHECK(WhyReader::Has(why.Filters(), "  \"Other\": 1 objects, not registered"));

    // 다시 넣은 것은 처음부터 센다.
    scene.Remove("Team");
    TestFilter next(Rule::Team);
    scene.Add("Team", next);
    CHECK(WhyReader::Has(why.Filters(), "; 0 questions, 0 in the last pass\n"));
    scene.Remove("Team");
    scene.Sync();
}

// 메모리가 모자라면 오류이고, 다음에는 된다.
TEST(NetServerWhy_FailedAllocationsAreTold) {
    ReplicationTypes types;
    NFailAllocator memory(types.allocator);
    ScopedNetAllocatorOverride scope(memory);
    FilterBed scene(types, 1);
    TestFilter team(Rule::Team);
    scene.Add("Team", team);
    const Object object = scene.SpawnCustom("Team", 3);
    for (uint32 number = 0; number < 40; ++number) {
        (void)scene.Spawn(number * 100.0);
    }

    scene.Sync(2);
    const uint32 here = scene.bed.Connection();
    uint32 failures = 0;
    for (uint32 which = 0; which < 4; ++which) {
        const auto describe = [&](StringBuilderBase& out) noexcept {
            return which == 0   ? scene.Server().DescribeWhy(object.id, {.connection = here}, out)
                   : which == 1 ? scene.Server().DescribeScope({.connection = here}, out)
                   : which == 2 ? scene.Server().DescribeGrid({}, out)
                                : scene.Server().DescribeFilters(out);
        };
        bool isDone = false;
        for (uint64 attempt = 1; !isDone; ++attempt) {
            REQUIRE(attempt < 100);
            StringBuilder<> text(types.allocator);
            memory.FailOnAttempt(attempt);
            const auto told = describe(text);
            isDone = memory.Attempts() < attempt;
            memory.DisableFailure();
            CHECK(static_cast<bool>(told) == isDone);
            CHECK((told || told.Error() == ErrorCode::OutOfMemory));
            failures += isDone ? 0 : 1;
        }

        // 글을 담을 자리가 모자라도 그렇다.
        NFailAllocator small(types.allocator);
        StringBuilder<16> text(small);
        small.FailFromAttempt(1);
        CHECK(describe(text).Error() == ErrorCode::OutOfMemory);
        small.DisableFailure();
    }

    CHECK(failures >= 4); // scope 하나, grid 둘, filters 하나
    scene.Remove("Team");
    scene.Sync();
}

// 무엇이든 하나 물은 뒤와 묻지 않은 뒤가 같은지 본다. 보낸 byte를 모두 이어 붙인다.
void Play(ReplicationTypes& types, uint64 seed, bool asks, Array<uint8>& sent) noexcept {
    constexpr uint32 Count = 30;
    RandomStream random(seed);
    FilterBed scene(types);
    WhyReader why(types, scene.Server());
    TestFilter team(Rule::Team, 3, true);
    scene.Add("Team", team);
    scene.SetTeam(0, 1);
    scene.SetTeam(1, 2);
    Array<Object> objects(types.allocator);
    for (uint32 number = 0; number < Count; ++number) {
        CHECK(objects.TryPushBack(number % 3 == 0   ? scene.SpawnCustom("Team", number % 4)
                                  : number % 3 == 1 ? scene.Spawn(number * 100.0)
                                                    : scene.bed.Add({.sync = false})));
        CHECK(scene.Server().SetSchedule(objects[number].id,
                                         {.minInterval = static_cast<uint8>(1 + number % 5)}));
    }

    const auto ask = [&]() noexcept {
        for (uint32 at = 0; asks && at < 2; ++at) {
            const uint32 connection = scene.bed.Connection(at);
            for (const Object& object : objects) {
                CHECK(!why.Why(object.id, connection).IsEmpty());
            }

            CHECK((!why.Scope(connection).IsEmpty() && !why.Grid().IsEmpty() &&
                   !why.Filters().IsEmpty()));
        }
    };
    for (uint32 pass = 0; pass < 80; ++pass) {
        for (uint32 change = 0; change < 6; ++change) {
            const uint32 number = random.NextUInt32Below(Count);
            const Object& object = objects[number];
            const double x = random.NextDouble01() * 5.0 * Range;
            if (number % 3 == 0) {
                scene.Put(object.id, x);
                scene.SetData(object.id, random.NextUInt32Below(4));
            } else if (number % 3 == 1) {
                scene.Place(object.id, x);
            }

            ++scene.bed.Server(object).score;
            scene.bed.server.Mark(object.root.Handle(), "score");
            scene.bed.Server(object).SendTell(static_cast<int32>(pass));
        }

        scene.View(0, random.NextDouble01() * 5.0 * Range);
        ask();
        scene.bed.Pass();
        ask();
        for (uint32 at = 0; at < 2; ++at) {
            TestPacket packet;
            scene.bed.Write(packet, at, 160);
            ask();
            const bool isDelivered = random.NextUInt32Below(4) != 0;
            CHECK(sent.TryAppend(packet.Body()));
            if (packet.bytes != 0) {
                CHECK((!isDelivered || scene.bed.Read(packet, at) == ErrorCode::None));
                scene.bed.Resolve(packet, isDelivered, at);
            }
        }
    }

    CHECK(sent.TryPushBack(static_cast<uint8>(team.asked)));
    scene.Remove("Team");
    scene.Sync();
}

TEST(NetServerWhy_AskingChangesNothing) {
    ReplicationTypes types;
    for (uint64 seed = 1; seed <= 6; ++seed) {
        Array<uint8> plain(types.allocator);
        Array<uint8> asked(types.allocator);
        Play(types, seed, false, plain);
        Play(types, seed, true, asked);
        CHECK((plain.Size() > 5'000 && plain.Size() == asked.Size()));
        bool isSame = plain.Size() == asked.Size();
        for (usize at = 0; isSame && at < plain.Size(); ++at) {
            isSame = plain[at] == asked[at];
        }

        CHECK(isSame);
    }
}

} // namespace net_server_why_tests_file
} // namespace rocks::net::test
