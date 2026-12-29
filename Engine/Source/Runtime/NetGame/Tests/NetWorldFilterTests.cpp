#include "NetPrefabCompanionTestSupport.h"
#include "NetWorldFilterTestSupport.h"

#include <Base/InitializerList.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetServerReplication.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/RpcActorFixture.generated.h>

// 게임이 정하는 필터를 쓰는 Actor의 자리와 판정의 시험이다(Docs/Design/GameNetworking 7.26절).
namespace rocks::net::test::net_world_filter_tests_file {

using Rule = GameRule::Rule;
using world_fixture::RpcComponent;

namespace {

void SetAbsolute(World& world, ObjectHandle actor, bool absolute) noexcept {
    CHECK(world.With<SceneComponent>(RootOf(world, actor), [&](SceneComponent& scene) noexcept {
        return scene.SetAbsolute(absolute, false, false);
    }));
}

NetPlacementMode ModeOf(FilterRange& bed, ObjectHandle actor) noexcept {
    return PlacementOf(bed.server, actor).mode;
}

// 떠나는 중이거나 멈춘 것은 받는 것이 아니다.
bool Receives(WorldLink& link, ObjectHandle actor) noexcept {
    const NetRecordState state =
        link.server.Server().RecordState(link.connection, link.server.Find(actor));
    return state == NetRecordState::Creating || state == NetRecordState::Present;
}

} // namespace

// 필터는 움직인 자리를 그 패스에 받는다. 순간이동은 묻는 차례를 기다리지 않는다.
TEST(NetWorldFilter_PlacesReachTheFilter) {
    FilterRange bed;
    const GameRule rule(Rule::Near);
    const GameRule slow(Rule::Near, 64);
    bed.Add("Near", rule);
    bed.Add("Slow", slow);
    const ObjectHandle walker = bed.SpawnHidden(0.0, "Near", 5);
    const ObjectHandle jumper = bed.SpawnHidden(0.0, "Slow");
    bed.Pass();
    CHECK((bed.Reach(walker, true, false) && bed.Reach(jumper, true, false)));
    CHECK((rule.last.actor == walker && rule.last.filterData == 5 && rule.last.hasPlace));
    for (const double x : {Away, 0.0, 5'000.0, 0.0}) {
        MoveActor(bed.world, walker, Vec3d(x, 0.0, 0.0));
        TeleportActor(bed.world, jumper, Vec3d(x, 0.0, 0.0));
        bed.Pass();
        CHECK((rule.last.place == Vec3d(x, 0.0, 0.0) && slow.last.place == rule.last.place));
        for (const ObjectHandle actor : {walker, jumper}) {
            CHECK(bed.Reach(actor, x == 0.0, x == Away));
        }
    }

    // 걸어간 것은 늦어도 64패스 안에 묻는다.
    MoveActor(bed.world, jumper, Vec3d(Away, 0.0, 0.0));
    bed.Pass(64);
    CHECK(bed.Reach(jumper, false, true));
    CHECK((bed.logs.warnings == 0 && bed.logs.errors == 0 && bed.logs.replicationErrors == 0));
}

// 루트가 없으면 자리가 없다고 묻고, 거리로 거르지 못한다는 경고는 남기지 않는다. 루트를 얻거나 잃은
// 것은 묻는 차례를 기다리지 않는다.
TEST(NetWorldFilter_RootsComeAndGo) {
    FilterRange bed;
    bed.logs.expectedText = "has no place";
    const GameRule rule(Rule::Near, 64);
    GameRule open(Rule::Open);
    open.isOpen = true;
    bed.Add("Near", rule);
    bed.Add("Open", open);
    const ObjectHandle manager = bed.SpawnHidden(0.0, "Open", 0, ObjectTypeIdOf<Actor>());
    const ObjectHandle walker = bed.SpawnHidden(0.0, "Near");
    bed.Pass();
    CHECK((bed.Reach(manager, true, true) && !open.last.hasPlace));
    CHECK((bed.Reach(walker, true, false) && rule.last.hasPlace));
    const ObjectHandle root = RootOf(bed.world, walker);
    for (uint32 round = 0; round < 3; ++round) {
        for (const bool hasRoot : {false, true}) {
            REQUIRE(bed.world.With<Actor>(walker, [&](Actor& actor) noexcept {
                return actor.SetRootComponent(hasRoot ? root : ObjectHandle{});
            }));
            bed.Pass();
            CHECK((rule.last.hasPlace == hasRoot && bed.Reach(walker, hasRoot, false)));
        }
    }

    CHECK((bed.logs.expected == 0 && bed.logs.warnings == 0 && bed.logs.errors == 0));
}

// 유한하지 않은 자리가 되면 마지막 자리로 묻는다. 배치와 필터가 타입마다 한 번씩 알린다.
TEST(NetWorldFilter_LostPlacesKeepTheLast) {
    FilterRange bed;
    const GameRule rule(Rule::Near);
    bed.Add("Near", rule);
    const ObjectHandle ship = bed.Spawn(0.0, false);
    const ObjectHandle walker = bed.SpawnHidden(0.0, "Near");
    AttachActor(bed.world, walker, RootOf(bed.world, ship));
    MoveActor(bed.world, walker, Vec3d(10.0, 0.0, 0.0));
    bed.Pass();
    REQUIRE(bed.Reach(walker, true, false));
    CHECK(
        bed.world.With<SceneComponent>(RootOf(bed.world, ship), [](SceneComponent& scene) noexcept {
            return scene.SetRelativeScale(Vec3d(1.0e200, 1.0, 1.0));
        }));
    for (const double x : {1.0e200, 2.0e200}) {
        MoveActor(bed.world, walker, Vec3d(x, 0.0, 0.0));
        bed.Pass();
        CHECK((bed.Reach(walker, true, false) && rule.last.place == Vec3d(10.0, 0.0, 0.0)));
    }

    CHECK(bed.logs.errors == 2);
}

// 다른 것을 타고 가는 것은 스스로 움직이지 않아도 지금 자리로 묻는다. 태운 것이 모두에게 가든,
// 거리로 거르든, 복제하지 않든 같다. 절대 위치인 것은 따라가지 않는다.
TEST(NetWorldFilter_RidersMoveWithTheirRide) {
    enum class Ride : uint8 {
        Always,
        Spatial,
        Local
    };
    for (const Ride ride : {Ride::Always, Ride::Spatial, Ride::Local}) {
        FilterRange bed;
        const GameRule rule(Rule::Near);
        bed.Add("Near", rule);
        const ObjectHandle train = bed.Spawn(0.0, ride != Ride::Local);
        if (ride == Ride::Always) {
            REQUIRE(bed.server.SetFilter(train, NetFilterKind::Always));
        }

        // 가운데의 것은 복제하지 않는다.
        const ObjectHandle seat = bed.Spawn(0.0, false);
        const ObjectHandle rider = bed.SpawnHidden(0.0, "Near");
        AttachActor(bed.world, seat, RootOf(bed.world, train));
        AttachActor(bed.world, rider, RootOf(bed.world, seat));
        bed.Pass();
        CHECK(bed.Reach(rider, true, false));
        for (const double x : {Away, 0.0, Away}) {
            MoveActor(bed.world, train, Vec3d(x, 0.0, 0.0));
            bed.Pass();
            CHECK(bed.Reach(rider, x == 0.0, x == Away));
        }

        SetAbsolute(bed.world, rider, true);
        bed.Pass();
        CHECK(bed.Reach(rider, true, false)); // 상대 자리 0이 월드 자리가 되었다
        MoveActor(bed.world, train, Vec3d(5'000.0, 0.0, 0.0));
        bed.Pass();
        CHECK(bed.Reach(rider, true, false));
        SetAbsolute(bed.world, rider, false);
        bed.Pass();
        CHECK(bed.Reach(rider, false, false));
        CHECK((bed.logs.warnings == 0 && bed.logs.errors == 0));
    }
}

// 태운 것에 바로 붙어 상대 자리로 가는 것은 움직인 것으로 적히지 않는다. 그래도 태운 것이 움직이면
// 지금 자리로 묻는다.
TEST(NetWorldFilter_AttachedRidersAreAskedAgain) {
    FilterRange bed;
    const GameRule rule(Rule::Near);
    bed.Add("Near", rule);
    const ObjectHandle train = bed.Spawn(0.0);
    REQUIRE(bed.server.SetFilter(train, NetFilterKind::Always));
    const ObjectHandle rider = bed.SpawnHidden(0.0, "Near");
    AttachActor(bed.world, rider, RootOf(bed.world, train));
    bed.Pass();
    REQUIRE(ModeOf(bed, rider) == NetPlacementMode::Attached);
    CHECK((bed.IsJudgedBy(rider, rider) && bed.Reach(rider, true, false)));
    for (const double x : {Away, 0.0, Away}) {
        MoveActor(bed.world, train, Vec3d(x, 0.0, 0.0));
        bed.Pass();
        REQUIRE(ModeOf(bed, rider) == NetPlacementMode::Attached);
        CHECK((rule.last.place == Vec3d(x, 0.0, 0.0) && bed.Reach(rider, x == 0.0, x == Away)));
    }

    CHECK((bed.logs.warnings == 0 && bed.logs.errors == 0));
}

// ServerReplication으로 바로 정한 그룹은 설정을 바꿔도 풀리지 않는다.
TEST(NetWorldFilter_SettingsKeepTheGroup) {
    FilterRange bed;
    NetServerReplication& server = bed.server.Server();
    const ObjectHandle flag = bed.Spawn(0.0);
    REQUIRE(bed.server.SetFilter(flag, NetFilterKind::Always));
    bed.Pass();
    const auto red = server.AddGroup("Red");
    const auto blue = server.AddGroup("Blue");
    REQUIRE((red && blue && server.SetGroupMember(red.Value(), bed.here, true) &&
             server.SetGroupMember(blue.Value(), bed.there, true)));
    REQUIRE(server.SetObjectGroup(bed.server.Find(flag), red.Value()));
    const auto changes = [&](bool isHere, bool isThere) noexcept {
        for (uint32 data = 0; data < 3; ++data) {
            bed.SetData(flag, data);
            CHECK(bed.Reach(flag, isHere, isThere));
            bed.Pass(4);
            CHECK(bed.Reach(flag, isHere, isThere));
        }
    };
    changes(true, false);
    REQUIRE(bed.server.replication->SetActorGroup(flag, blue.Value()));
    bed.Pass(4);
    changes(false, true);
    REQUIRE(bed.server.replication->SetActorGroup(flag, {}));
    bed.Pass(4);
    changes(true, true);
}

// 필터와 값이 같은 채 붙은 것은 붙은 곳의 답을 함께 쓴다. 자기 자리로는 다른 답이 나올 데에 있다.
// 어느 쪽이든 달라지거나 떼면 그 패스에 스스로 묻는다.
TEST(NetWorldFilter_CarriedItemsShareTheAnswer) {
    FilterRange bed;
    const GameRule rule(Rule::Near);
    const GameRule other(Rule::Near);
    bed.Add("Near", rule);
    bed.Add("Other", other);
    World& world = bed.world;
    const ObjectHandle pawn = bed.SpawnHidden(0.0, "Near", 1);
    const ObjectHandle weapon = bed.SpawnHidden(2'000.0, "Near", 1);
    const ObjectHandle scope = bed.SpawnHidden(2'000.0, "Near", 1);
    const auto shares = [&](bool weaponDoes, bool scopeDoes) noexcept {
        bed.Pass();
        const ObjectHandle weaponJudge = weaponDoes ? pawn : weapon;
        CHECK(bed.IsJudgedBy(pawn, pawn));
        CHECK(bed.IsJudgedBy(weapon, weaponJudge));
        CHECK(bed.IsJudgedBy(scope, scopeDoes ? weaponJudge : scope));
        CHECK(bed.Reach(pawn, true, false));
        CHECK(bed.Reach(weapon, weaponDoes, false));
        CHECK(bed.Reach(scope, weaponDoes && scopeDoes, false));
        CHECK((ModeOf(bed, weapon) == NetPlacementMode::Attached) == weaponDoes);
    };
    shares(false, false);
    AttachActor(world, weapon, RootOf(world, pawn));
    AttachActor(world, scope, RootOf(world, weapon));
    shares(true, true);
    CHECK(rule.last.actor == pawn);

    // 값이 다르다.
    bed.SetData(weapon, 2);
    shares(false, false);
    bed.SetData(scope, 2);
    shares(false, true);
    bed.SetData(pawn, 2);
    shares(true, true);
    bed.SetData(pawn, 1);
    shares(false, true);
    for (const ObjectHandle actor : {scope, weapon}) {
        bed.SetData(actor, 1);
    }

    shares(true, true);

    // 이름이 다르다.
    bed.Hide(scope, "Other");
    shares(true, false);
    CHECK((other.last.actor == scope && other.last.place == LocationOf(world, scope)));
    bed.Hide(scope, "Near");
    shares(true, true);
    bed.Hide(weapon, "Other");
    shares(false, false);
    bed.Hide(weapon, "Near");
    shares(true, true);

    // 떼고 다시 붙인다.
    DetachActor(world, weapon);
    shares(false, true);
    AttachActor(world, weapon, RootOf(world, pawn));
    MoveActor(world, weapon, Vec3d(2'000.0, 0.0, 0.0));
    shares(true, true);

    // 붙은 곳이 필터를 쓰지 않는다. 돌아오면 다시 함께 쓴다.
    REQUIRE(SetActorFilter(world, pawn, NetFilterKind::Always));
    bed.Pass();
    CHECK((bed.IsJudgedBy(weapon, weapon) && bed.IsJudgedBy(scope, weapon)));
    CHECK((bed.Reach(pawn, true, true) && bed.Reach(weapon, false, false)));
    bed.Hide(pawn, "Near");
    shares(true, true);

    // 붙은 곳의 복제가 끝난다.
    REQUIRE(bed.server.SetReplicated(pawn, false));
    bed.Pass();
    CHECK((bed.IsJudgedBy(weapon, weapon) && bed.IsJudgedBy(scope, weapon)));
    CHECK((bed.Reach(weapon, false, false) && bed.Reach(scope, false, false)));
    CHECK((bed.logs.warnings == 0 && bed.logs.errors == 0 && bed.logs.replicationErrors == 0));
}

// 함께 쓰는 답과 소유는 따로다. 무기의 소유자는 Pawn을 받지 못해도 무기를 받고, 그때 무기는 월드
// 자리로 간다.
TEST(NetWorldFilter_OwnersReceiveWhatIsHidden) {
    FilterRange bed;
    const GameRule rule(Rule::Near);
    bed.Add("Near", rule);
    const ObjectHandle controller = bed.server.Spawn(ObjectTypeIdOf<Actor>(), false);
    bed.server.replication->SyncPlayer(bed.there, controller, {});
    const ObjectHandle pawn = bed.SpawnHidden(0.0, "Near");
    const ObjectHandle weapon = bed.SpawnHidden(0.0, "Near");
    AttachActor(bed.world, weapon, RootOf(bed.world, pawn));
    bed.Pass();
    CHECK((bed.Reach(pawn, true, false) && bed.Reach(weapon, true, false)));
    CHECK(ModeOf(bed, weapon) == NetPlacementMode::Attached);
    REQUIRE(bed.server.SetOwner(weapon, controller));
    bed.Pass();
    CHECK((bed.Reach(pawn, true, false) && bed.Reach(weapon, true, true)));
    CHECK((bed.IsJudgedBy(weapon, pawn) && ModeOf(bed, weapon) == NetPlacementMode::World));
    REQUIRE(bed.server.SetOwner(pawn, controller));
    bed.Pass();
    CHECK((bed.Reach(pawn, true, true) && ModeOf(bed, weapon) == NetPlacementMode::Attached));
    REQUIRE(bed.server.SetOwner(weapon, {}));
    REQUIRE(bed.server.SetOwner(pawn, {}));
    bed.Pass();
    CHECK((bed.Reach(pawn, true, false) && bed.Reach(weapon, true, false)));
}

// 같은 값을 다시 정하면 묻는 차례를 기다리지 않는다. 답을 빌려 쓰는 것에 정해도 그렇다.
TEST(NetWorldFilter_RepeatedValuesAreAskedAtOnce) {
    for (const bool throughWeapon : {false, true}) {
        FilterRange bed;
        GameRule rule(Rule::Open, 64);
        bed.Add("Open", rule);
        const ObjectHandle pawn = bed.SpawnHidden(0.0, "Open", 7);
        const ObjectHandle weapon = bed.SpawnHidden(0.0, "Open", 7);
        AttachActor(bed.world, weapon, RootOf(bed.world, pawn));
        bed.Pass();
        for (uint32 round = 0; round < 6; ++round) {
            rule.isOpen = !rule.isOpen;
            bed.SetData(throughWeapon ? weapon : pawn, 7);
            bed.Pass();
            CHECK(bed.IsJudgedBy(weapon, pawn));
            CHECK(bed.Reach(pawn, rule.isOpen, rule.isOpen));
            CHECK(bed.Reach(weapon, rule.isOpen, rule.isOpen));
        }
    }
}

// 실행 중에 필터를 바꾸면 다음 송신부터 새 필터다. 계속 받는 연결에서는 같은 객체로 남는다.
TEST(NetWorldFilter_ChangesApplyAtOnce) {
    FilterRange bed;
    GameRule rule(Rule::Open, 64);
    bed.Add("Open", rule);
    const ObjectHandle ghost = bed.Spawn(0.0);
    bed.Pass();
    REQUIRE(bed.Reach(ghost, true, false));
    const NetObjectId object = bed.server.Find(ghost);
    bed.Hide(ghost, "Open");
    bed.Pass();
    CHECK(bed.Reach(ghost, false, false));
    REQUIRE(SetActorFilter(bed.world, ghost, NetFilterKind::Spatial));
    bed.Pass();
    CHECK(bed.Reach(ghost, true, false));
    // 한 프레임에 켰다 끄면 아무 일도 없다. 필터에 묻지도 않는다.
    const uint32 asked = rule.asked;
    bed.Hide(ghost, "Open");
    REQUIRE(SetActorFilter(bed.world, ghost, NetFilterKind::Spatial));
    bed.Pass();
    CHECK((bed.Reach(ghost, true, false) && rule.asked == asked));
    rule.isOpen = true;
    bed.Hide(ghost, "Open");
    bed.Pass();
    CHECK(bed.Reach(ghost, true, true));
    // 모두에게 가는 동안 움직인 자리를 쓴다.
    MoveActor(bed.world, ghost, Vec3d(Away, 0.0, 0.0));
    bed.Pass();
    REQUIRE(SetActorFilter(bed.world, ghost, NetFilterKind::Spatial));
    bed.Pass(4);
    CHECK((bed.Reach(ghost, false, true) && bed.server.Find(ghost) == object));
    CHECK((bed.logs.warnings == 0 && bed.logs.errors == 0 && bed.logs.replicationErrors == 0));
}

// 어디서 메모리가 없어도 감춘 것은 한 번도 나가지 않고, 생기면 저절로 되돌아온다. 필터의 이름을
// 적지 못한 것은 소유자에게만 간다.
TEST(NetWorldFilter_FailedAllocationsNeverLeak) {
    for (const bool isAddedFirst : {true, false}) {
        uint32 failures = 0;
        bool reached = true;
        for (uint64 attempt = 1; reached; ++attempt) {
            REQUIRE(attempt < 500);
            FilterRange bed;
            const GameRule rule(Rule::Far);
            if (isAddedFirst) {
                bed.Add("Far", rule);
            }

            const ObjectHandle controller = bed.server.Spawn(ObjectTypeIdOf<Actor>(), false);
            bed.server.replication->SyncPlayer(bed.here, controller, {});
            const ObjectHandle hidden = bed.Spawn(0.0, false);
            const ObjectHandle owned = bed.Spawn(0.0, false);
            const ObjectHandle shown = bed.Spawn(Away, false);
            const ObjectHandle changed = bed.Spawn(0.0);
            REQUIRE(bed.server.SetOwner(owned, controller));
            bed.Pass();
            REQUIRE(bed.Reach(changed, true, false));

            bed.server.failing.FailOnAttempt(attempt);
            for (const ObjectHandle actor : {hidden, owned, shown}) {
                bed.Hide(actor, "Far");
                (void)bed.server.SetReplicated(actor, true); // World의 메모리는 있다
            }

            bed.Hide(changed, "Far");
            for (uint32 pass = 0; pass < 2; ++pass) {
                bed.Pass();
                CHECK((bed.Reach(hidden, false, false) && !bed.There(owned)));
                CHECK(!bed.There(changed));
            }

            reached = bed.server.failing.Attempts() >= attempt;
            failures += reached ? 1 : 0;
            bed.server.failing.DisableFailure();
            if (!isAddedFirst) {
                bed.Add("Far", rule);
            }

            bed.Pass(3);
            CHECK((bed.Reach(hidden, false, false) && bed.Reach(owned, true, false)));
            CHECK((bed.Reach(shown, true, true) && bed.Reach(changed, false, false)));
        }

        CHECK(failures > 0);
    }
}

// 딸린 것은 이끄는 것의 필터와 값으로 정한다. 자기 값을 정해도 바뀌지 않는다. 떨어지면 자기 것을
// 쓰고, 그 아래의 것이 그것을 따른다.
TEST(NetWorldFilter_CompanionsUseTheirLeader) {
    constexpr CrewMember Members[] = {{.replicated = true}, {.parent = 0}, {.parent = 1}};
    GameLogCounter logs(NetAllocator());
    const GameRule team(Rule::Team, 64);
    GameRule open(Rule::Open, 64);
    CrewLink link;
    link.Open(Members);
    REQUIRE((link.IsCompanion(1) && link.IsCompanion(2) && link.IsJoined(2)));
    World& world = link.Server();
    NetServerReplication& replication = link.server.Server();
    const auto named = [&](StringView text) noexcept {
        auto name = link.server.names.TryIntern(text);
        CHECK(name);
        return name ? name.Value() : Name{};
    };
    REQUIRE(
        (replication.AddFilter(named("Team"), team) && replication.AddFilter(named("Open"), open)));
    replication.SetFilterData(link.connection, 1);
    const ObjectHandle kept[] = {link.Here(0), link.Here(1), link.Here(2)};
    const auto judge = [&](usize index) noexcept { return replication.JudgeOf(link.IdOf(index)); };
    const auto joined = [&](bool truck, bool crate, bool lid) noexcept {
        return link.IsJoined(0) == truck && link.IsJoined(1) == crate && link.IsJoined(2) == lid;
    };
    REQUIRE(SetActorFilter(world, link.There(0), NetFilterKind::Custom, named("Team")));
    REQUIRE(SetActorFilterData(world, link.There(0), 1));
    link.Settle(6);
    CHECK((judge(0) == link.IdOf(0) && judge(1) == judge(0) && judge(2) == judge(0)));
    for (usize index = 0; index < 3; ++index) {
        CHECK((link.IsJoined(index) && link.Here(index) == kept[index]));
        CHECK((index == 0 || link.IsPlaced(index)));
    }

    const uint32 asked = team.asked;
    for (uint32 step = 0; step < 10; ++step) {
        for (const usize index : {1, 2}) {
            REQUIRE(SetActorFilterData(world, link.There(index), 0));
        }

        link.Settle(1);
        CHECK((judge(1) == link.IdOf(0) && judge(2) == link.IdOf(0) && joined(true, true, true)));
    }

    CHECK(team.asked <= asked + 1); // 제 차례가 한 번 왔을 수 있다
    for (const uint32 data : {2u, 1u, 0u, 1u}) {
        REQUIRE(SetActorFilterData(world, link.There(0), data));
        link.Settle(6);
        CHECK(joined(data == 1, data == 1, data == 1));
    }

    DetachActor(world, link.There(1));
    REQUIRE(SetActorFilter(world, link.There(1), NetFilterKind::Custom, named("Open")));
    link.Settle(6);
    CHECK((judge(1) == link.IdOf(1) && judge(2) == judge(1) && joined(true, false, false)));
    for (uint32 round = 0; round < 6; ++round) {
        open.isOpen = !open.isOpen;
        REQUIRE(SetActorFilterData(world, link.There(1), 0));
        link.server.Frame();
        link.server.Send();
        CHECK(Receives(link, link.There(1)) == open.isOpen);
        CHECK(Receives(link, link.There(2)) == open.isOpen);
        link.Settle();
    }

    REQUIRE(SetActorFilter(world, link.There(1), NetFilterKind::Always));
    link.Settle(6);
    CHECK((joined(true, true, true) && link.IsPlaced(1) && link.IsPlaced(2)));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 감춘 프레임에 부른 RPC는 가지 않고 다시 보일 때 살아나지도 않는다.
TEST(NetWorldFilter_CallsAfterHidingDoNotGo) {
    GameLogCounter logs(NetAllocator());
    GameRule rule(Rule::Open, 64);
    PlacementLink link;
    auto name = link.server.names.TryIntern("Open");
    REQUIRE((name && link.server.Server().AddFilter(name.Value(), rule)));
    const ObjectHandle ghost = link.Add();
    auto bell = link.Server().AddComponent<RpcComponent>(ghost);
    REQUIRE(bell);
    FlagComponent(link.Server(), bell.Value());
    // 이쪽의 것이 남아야 온 것을 셀 수 있다.
    REQUIRE(link.server.Configure(ghost, NetFilterKind::Always, true));
    link.Settle(6);
    const ObjectHandle here = link.RemoteOf(bell.Value());
    REQUIRE(link.client.IsLiveComponent(here));
    const auto ring = [&]() noexcept {
        NetServerReplication& replication = link.server.Server();
        const NetObjectPart* part = replication.PartOf(replication.FindReference(bell.Value()));
        REQUIRE(part != nullptr);
        const Span<const NetRpcSchema> rpcs = replication.Table().At(part->schema)->Rpcs();
        uint32 number = 0;
        while (number < rpcs.Size() &&
               rpcs[number].FullName() != StringView("RpcComponent::Ring")) {
            ++number;
        }

        REQUIRE(number < rpcs.Size());
        (void)replication.Rpcs().Submit(bell.Value(), number, {}, 0); // 받을 연결이 없을 수 있다
    };
    const auto rings = [&]() noexcept {
        uint32 count = 0;
        CHECK(link.Client().With<RpcComponent>(
            here, [&](RpcComponent& value) noexcept { count = value.rings; }));
        return count;
    };
    ring();
    link.Settle(6);
    CHECK(rings() == 1);

    REQUIRE(SetActorFilter(link.Server(), ghost, NetFilterKind::Custom, name.Value()));
    ring();
    link.Settle(6);
    ring();
    link.Settle(6);
    CHECK((rings() == 1 && !Receives(link, ghost)));

    // 다시 보이게 한 프레임에 부른 것은 간다.
    rule.isOpen = true;
    REQUIRE(SetActorFilterData(link.Server(), ghost, 0));
    ring();
    link.Settle(6);
    CHECK((rings() == 2 && link.RemoteOf(bell.Value()) == here));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

} // namespace rocks::net::test::net_world_filter_tests_file
