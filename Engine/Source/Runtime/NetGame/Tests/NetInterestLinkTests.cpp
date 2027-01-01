#include "NetInterestTestSupport.h"
#include "NetPrefabCompanionTestSupport.h"
#include "NetWorldLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetServerReplication.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <WorldTestFixtures/RpcActorFixture.generated.h>

// 거리로 들고 나는 것이 클라이언트에서 온전한지의 시험이다(Docs/Design/GameNetworking 7.14·7.15절).
// 클라이언트는 원점을 보고 있다.
namespace rocks::net::test::net_interest_link_tests_file {

using world_fixture::PlacedActor;

namespace {

void LookFrom(PlacementLink& link, double x) noexcept {
    const Vec3d views[] = {{x, 0.0, 0.0}};
    link.server.Server().Interest().SetViews(link.connection, views);
}

// 반경이 Range인 Spatial Actor다.
ObjectHandle AddSpatial(PlacementLink& link, double x) noexcept {
    const ObjectHandle actor = link.server.Spawn(PlacedType(), false);
    MoveActor(link.Server(), actor, Vec3d(x, 0.0, 0.0));
    WriteFilter(link.Server(), actor, NetFilterKind::Spatial);
    WriteCullDistance(link.Server(), actor, static_cast<float>(Range));
    CHECK(link.server.SetReplicated(actor, true));
    return actor;
}

bool IsThere(PlacementLink& link, ObjectHandle actor) noexcept {
    return link.client.IsLive(link.Remote(actor));
}

constexpr CrewMember Flag{.replicated = true};
// 서버의 bell이 AllClients RPC를 부른다. bell은 복제하는 RpcComponent다.
void Ring(ServerWorld& server, ObjectHandle bell) noexcept {
    NetServerReplication& replication = server.Server();
    const NetObjectPart* part = replication.PartOf(replication.FindReference(bell));
    REQUIRE(part != nullptr);
    const Span<const NetRpcSchema> rpcs = replication.Table().At(part->schema)->Rpcs();
    uint32 number = 0;
    while (number < rpcs.Size() && rpcs[number].FullName() != StringView("RpcComponent::Ring")) {
        ++number;
    }

    REQUIRE(number < rpcs.Size());
    CHECK(replication.Rpcs().Submit(bell, number, {}, 0).drop == NetRpcDrop::None);
}

constexpr CrewMember Truck{.replicated = true, .filter = NetFilterKind::Spatial};
// 1번은 0번에, 2번은 1번에 붙은 딸린 것이다. 저마다 자기 필터가 있지만 쓰지 않는다.
constexpr CrewMember Flagged[] = {
    Flag, {.parent = 0}, {.parent = 1, .filter = NetFilterKind::OwnerOnly}};
constexpr CrewMember TwoTrucks[] = {Truck, Truck, {.parent = 0}, {.parent = 2}};

} // namespace

// 운전자와 승객이 탄 채 경계를 오가면 클라이언트에도 함께 생기고 함께 없어진다. 패킷을 잃어도 끝은
// 같다.
TEST(NetInterestLink_VehiclesCrossTheEdge) {
    for (const uint32 lossPercent : {0u, 30u}) {
        GameLogCounter logs(NetAllocator());
        PlacementLink link;
        RandomStream random(7);
        link.loss = lossPercent != 0 ? &random : nullptr;
        link.lossPercent = lossPercent;
        LookFrom(link, 0.0);
        const ObjectHandle car = AddSpatial(link, 0.0);
        const ObjectHandle driver = AddSpatial(link, 0.0);
        const ObjectHandle rider = AddSpatial(link, 0.0);
        AttachActor(link.Server(), driver, RootOf(link.Server(), car));
        AttachActor(link.Server(), rider, RootOf(link.Server(), car));
        MoveActor(link.Server(), rider, Vec3d(-50.0, 30.0, 0.0));
        for (uint32 trip = 0; trip < 6; ++trip) {
            const bool isNear = trip % 2 == 0;
            for (const double x : {900.0, 1'150.0}) {
                MoveActor(link.Server(), car, Vec3d(x, 0.0, 0.0));
                (void)link.Step();
            }

            MoveActor(link.Server(), car, Vec3d(isNear ? 100.0 * trip : 5'000.0, 0.0, 0.0));
            link.Settle(lossPercent == 0 ? 6 : 30);
            for (const ObjectHandle actor : {car, driver, rider}) {
                CHECK(isNear ? link.Matches(actor) : !IsThere(link, actor));
            }
        }

        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// 루트만 떼면 옛 부모에 남은 component는 부모를 받지 않는 연결에서 월드 자리로 간다.
TEST(NetInterestLink_PartsStayBehindWhenRootsLeave) {
    GameLogCounter logs(NetAllocator());
    PlacementLink link;
    LookFrom(link, 0.0);
    const ObjectHandle ship = AddSpatial(link, 0.0);
    const ObjectHandle robot = AddSpatial(link, 0.0);
    const ObjectHandle hand = MountOf(link.Server(), robot);
    AttachActor(link.Server(), robot, RootOf(link.Server(), ship));
    AttachComponent(link.Server(), hand, ArmOf(link.Server(), ship));
    link.Settle();
    CHECK((link.Matches(ship) && link.Matches(robot) && link.MatchesPart(hand)));
    DetachActor(link.Server(), robot);
    link.Settle();
    // 배는 아직 이쪽에 있지만 로봇과 함께 다니지 않는다. 붙은 값으로는 갈 수 없다.
    const auto isInPlace = [&]() noexcept {
        return ComponentLocationOf(link.Client(), link.RemoteOf(hand)) ==
               ComponentLocationOf(link.Server(), hand);
    };
    CHECK((link.Matches(robot) && isInPlace()));
    CHECK(ParentOf(link.Client(), link.RemoteOf(hand)).IsNull());
    MoveActor(link.Server(), ship, Vec3d(5'000.0, 0.0, 0.0));
    link.Settle(6);
    CHECK((!IsThere(link, ship) && link.Matches(robot) && link.MatchesPart(hand)));
    // 다시 타면 함께 나간다.
    AttachActor(link.Server(), robot, RootOf(link.Server(), ship));
    link.Settle(6);
    CHECK((!IsThere(link, ship) && !IsThere(link, robot)));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 붙인 프레임에 복제를 끝내도 붙은 채로 남는다. 딸린 것이 없는 World다.
TEST(NetInterestLink_AttachedInTheLastFrame) {
    for (const bool newParent : {false, true}) {
        GameLogCounter logs(NetAllocator());
        PlacementLink link;
        LookFrom(link, 0.0);
        const ObjectHandle old = newParent ? ObjectHandle{} : AddSpatial(link, 10.0);
        const ObjectHandle child = AddSpatial(link, 20.0);
        link.Settle();
        const ObjectHandle mine = link.Remote(child);
        REQUIRE(link.client.IsLive(mine));
        const ObjectHandle parent = newParent ? AddSpatial(link, 10.0) : old;
        link.server.Frame(); // 새 부모를 등록한다. 아직 보내지 않았다
        AttachActor(link.Server(), child, RootOf(link.Server(), parent));
        REQUIRE(link.server.Stop(child, true));
        link.Settle();
        const ObjectHandle under = link.Remote(parent);
        REQUIRE((link.client.IsLive(mine) && link.client.IsLive(under)));
        CHECK(ParentOf(link.Client(), RootOf(link.Client(), mine)) == RootOf(link.Client(), under));
        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// 모두에게 가던 깃발을 거리로 거르고 막 만든 먼 차에 붙이면 깃발과 딸린 것이 함께 나가고, 가까운
// 차면 아무것도 다시 만들지 않는다.
TEST(NetInterestLink_CompanionsFollowTheFlag) {
    for (const bool isNear : {true, false}) {
        GameLogCounter logs(NetAllocator());
        CrewLink link;
        LookFrom(link, 0.0);
        link.Open(Flagged);
        CHECK((link.IsPlaced(1) && link.IsPlaced(2) && link.IsCompanion(1) && link.IsCompanion(2)));
        const ObjectHandle here[] = {link.Here(0), link.Here(1), link.Here(2)};
        WriteFilter(link.Server(), link.There(0), NetFilterKind::Spatial);
        const ObjectHandle car = AddSpatial(link, isNear ? 0.0 : Away);
        AttachActor(link.Server(), link.There(0), RootOf(link.Server(), car));
        for (uint32 step = 0; step < 8; ++step) {
            link.Settle(1);
            for (usize index = 0; index < 3 && isNear; ++index) {
                CHECK((link.Here(index) == here[index] && link.IsJoined(index)));
            }

            // 먼 차는 한 번도 생기지 않는다.
            CHECK(IsThere(link, car) == isNear);
        }

        for (usize index = 0; index < 3; ++index) {
            CHECK((link.IsJoined(index) == isNear && link.HasLeadersAudience(link.There(index))));
            CHECK((!isNear || index == 0 || link.IsPlaced(index)));
        }

        // 차가 오가면 모두 함께다.
        for (const double x : {Away, 0.0, Away}) {
            MoveActor(link.Server(), car, Vec3d(x, 0.0, 0.0));
            link.Settle(6);
            for (usize index = 0; index < 3; ++index) {
                CHECK(link.IsJoined(index) == (x == 0.0));
            }
        }

        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// 딸린 것이 다른 트럭으로 옮겨 가면 그 트럭의 묶음이다. 둘이 모두 떠나면 스스로 잰다.
TEST(NetInterestLink_CompanionsChangeTheirLeader) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    LookFrom(link, 0.0);
    link.Open(TwoTrucks);
    World& world = link.Server();
    const auto rootOf = [&](usize index) noexcept {
        return link.server.Server().Interest().RootOf(link.IdOf(index).Index());
    };
    CHECK((rootOf(2) == link.IdOf(0).Index() && rootOf(3) == link.IdOf(0).Index()));
    MoveActor(world, link.There(1), Vec3d(Away, 0.0, 0.0));
    link.Settle(6);
    CHECK((link.IsJoined(0) && !link.IsJoined(1) && link.IsPlaced(2) && link.IsPlaced(3)));
    AttachActor(world, link.There(2), ArmOf(world, link.There(1)));
    link.Settle(6);
    CHECK((rootOf(2) == link.IdOf(1).Index() && rootOf(3) == link.IdOf(1).Index()));
    CHECK((link.IsJoined(0) && !link.IsJoined(2) && !link.IsJoined(3)));
    AttachActor(world, link.There(2), ArmOf(world, link.There(0)));
    link.Settle(6);
    CHECK((link.IsPlaced(2) && link.IsPlaced(3) && rootOf(3) == link.IdOf(0).Index()));

    // 이끄는 것이 먼 데서 사라지면 딸린 것은 자기 필터를 쓴다. Always다.
    AttachActor(world, link.There(2), ArmOf(world, link.There(1)));
    link.Settle(6);
    CHECK(!link.IsJoined(2));
    REQUIRE(world.DestroyActor(link.There(1)));
    link.Settle(6);
    CHECK((link.IsJoined(2) && link.IsJoined(3) && rootOf(2) == 0));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 딸린 것의 반경은 묶음을 넓히지 않는다. 스스로 복제하는 것이 딸린 것에 붙으면 거기서 끊는다.
TEST(NetInterestLink_CompanionsNeitherWidenNorCarry) {
    GameLogCounter logs(NetAllocator());
    constexpr CrewMember Members[] = {Truck, {.parent = 0}};
    CrewLink link;
    LookFrom(link, 0.0);
    link.Open(Members);
    REQUIRE(link.IsCompanion(1));
    const auto indexOf = [&](usize index) noexcept { return link.IdOf(index).Index(); };
    NetInterest& interest = link.server.Server().Interest();
    const double reach = interest.ReachOf(indexOf(0));
    WriteCullDistance(link.Server(), link.There(1), 500'000.0f);
    link.Settle();
    CHECK((interest.RootOf(indexOf(1)) == indexOf(0) && interest.ReachOf(indexOf(0)) == reach));

    // 딸린 것이 움직여도 묶음의 거리를 다시 재지 않는다. 스스로 복제하는 것이 움직이면 잰다.
    const ObjectHandle rider = AddSpatial(link, 0.0);
    AttachActor(link.Server(), rider, RootOf(link.Server(), link.There(0)));
    link.Settle();
    const NetInterestSource& source = link.server.replication->InterestSource();
    const uint64 read = source.MembersRead();
    MoveActor(link.Server(), link.There(1), Vec3d(30.0, 0.0, 0.0));
    link.Settle();
    CHECK(source.MembersRead() == read + 1); // 자기 자리만 읽는다
    CHECK(interest.PlaceOf(indexOf(1)) == LocationOf(link.Server(), link.There(1)));
    MoveActor(link.Server(), rider, Vec3d(40.0, 0.0, 0.0));
    link.Settle();
    CHECK((source.MembersRead() == read + 2 && link.Matches(rider)));

    const ObjectHandle bird = AddSpatial(link, 0.0);
    AttachActor(link.Server(), bird, RootOf(link.Server(), link.There(1)));
    link.Settle();
    const uint32 self = link.server.Find(bird).Index();
    CHECK((interest.RootOf(self) == self && interest.ReachOf(self) == Range));
    CHECK((link.Matches(bird) && IsQuiet(logs) && link.error == ErrorCode::None));
}

// 트럭에서 떨어진 딸린 것은 스스로 뿌리가 되고, 그 아래의 것도 옮겨 온다. 같은 프레임에 아래의 것이
// 먼저 움직였어도 그렇다.
TEST(NetInterestLink_DetachedCompanionsTakeTheirOwn) {
    constexpr CrewMember Members[] = {
        Truck, {.parent = 0, .filter = NetFilterKind::Spatial}, {.parent = 1}};
    for (const bool lastMovesFirst : {false, true}) {
        GameLogCounter logs(NetAllocator());
        CrewLink link;
        LookFrom(link, 0.0);
        link.Open(Members);
        REQUIRE((link.IsCompanion(1) && link.IsCompanion(2)));
        NetInterest& interest = link.server.Server().Interest();
        const auto rootOf = [&](usize index) noexcept {
            return interest.RootOf(link.IdOf(index).Index());
        };
        CHECK((rootOf(1) == rootOf(0) && rootOf(2) == rootOf(0)));
        if (lastMovesFirst) {
            MoveActor(link.Server(), link.There(2), Vec3d(5.0, 0.0, 0.0));
        }

        DetachActor(link.Server(), link.There(1));
        link.Settle();
        CHECK((rootOf(0) == link.IdOf(0).Index() && rootOf(1) == link.IdOf(1).Index()));
        CHECK((rootOf(2) == rootOf(1) && link.IsJoined(1) && link.IsJoined(2)));
        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// 레벨에 놓인 것도 저장한 반경으로 거른다. 레벨과 함께 등록한 것과, 뒤에 복제를 켠 것이 같다.
TEST(NetInterestLink_PlacedActorsKeepTheirRange) {
    GameLogCounter logs(NetAllocator());
    LevelLink link([](World& author, SavedLevel& level, ObjectHandle) noexcept {
        for (const uint32 member : {LevelPlain, LevelDormant}) {
            const ObjectHandle actor = author.FindActorByEntityId(level.entities[member]);
            WriteFilter(author, actor, NetFilterKind::Spatial);
            WriteCullDistance(author, actor, static_cast<float>(Range));
        }
    });
    LookFrom(link, 0.0);
    link.OpenBoth();
    CHECK(link.server.SetReplicated(link.There(LevelDormant), true));
    NetInterest& interest = link.server.Server().Interest();
    for (const double x : {0.0, 3.0 * Range, 0.0}) {
        for (const uint32 member : {LevelPlain, LevelDormant}) {
            MoveActor(link.Server(), link.There(member), Vec3d(x, 0.0, 0.0));
        }

        link.Settle(6);
        for (const uint32 member : {LevelPlain, LevelDormant}) {
            const uint32 index = link.server.Find(link.There(member)).Index();
            REQUIRE(index != 0);
            CHECK(interest.ReachOf(index) == Range);
            CHECK(interest.IsNear(link.connection, index) == (x == 0.0));
            CHECK((x != 0.0 || link.Follows(member)));
        }
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 이끄는 것이 처음부터 없는 딸린 것은 자기 반경으로 잰다. 실행 중에 바꾼 것도 그렇다.
TEST(NetInterestLink_LooseCompanionsUseTheirOwnRange) {
    GameLogCounter logs(NetAllocator());
    constexpr CrewMember Members[] = {{.replicated = true}, {.filter = NetFilterKind::Spatial}};
    CrewLink link;
    LookFrom(link, 5'000.0);
    link.Open(Members);
    REQUIRE((link.IsCompanion(1) && link.IsJoined(0) && link.IsJoined(1)));
    for (const float range : {1'000.0f, 6'000.0f, 2'000.0f}) {
        WriteCullDistance(link.Server(), link.There(1), range);
        link.Settle(6);
        CHECK((link.IsJoined(0) && link.IsJoined(1) == (range == 6'000.0f)));
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 깃발을 거리로 거르고 막 만든 차에 붙이는 프레임에 쌓여 있던 신뢰 RPC는 한 번씩 돈다.
TEST(NetInterestLink_CallsSurviveNewGroups) {
    for (const uint32 lossPercent : {0u, 30u}) {
        GameLogCounter logs(NetAllocator());
        PlacementLink link;
        RandomStream random(11);
        link.loss = lossPercent != 0 ? &random : nullptr;
        link.lossPercent = lossPercent;
        LookFrom(link, 0.0);
        const ObjectHandle flag = link.Add();
        auto bell = link.Server().AddComponent<world_fixture::RpcComponent>(flag);
        REQUIRE(bell);
        FlagComponent(link.Server(), bell.Value());
        link.Settle(6);
        const ObjectHandle here = link.Remote(flag);
        REQUIRE((link.client.IsLive(here) && !link.RemoteOf(bell.Value()).IsNull()));
        for (uint32 call = 0; call < 3; ++call) {
            Ring(link.server, bell.Value());
        }

        WriteFilter(link.Server(), flag, NetFilterKind::Spatial);
        const ObjectHandle car = AddSpatial(link, 0.0);
        AttachActor(link.Server(), flag, RootOf(link.Server(), car));
        Ring(link.server, bell.Value());
        (void)link.Step();
        Ring(link.server, bell.Value());
        for (uint32 pass = 0; pass < 40; ++pass) {
            (void)link.Step();
        }

        CHECK((link.Remote(flag) == here && link.Matches(flag) && link.Matches(car)));
        CHECK(link.Client().With<world_fixture::RpcComponent>(
            link.RemoteOf(bell.Value()),
            [](world_fixture::RpcComponent& value) noexcept { CHECK(value.rings == 5); }));

        // 다음 판정을 기다리는 것이 남은 채로 World가 끝난다.
        WriteFilter(link.Server(), flag, NetFilterKind::Always);
        WriteFilter(link.Server(), flag, NetFilterKind::Spatial);
        Ring(link.server, bell.Value());
        CHECK(link.server.Server().Rpcs().HeldCalls() == 1);
        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// 복제하지 않는 배의 짐과, 루트는 그대로이고 발판만 움직이는 승강기의 상자는 클라이언트에서도
// 제자리다.
TEST(NetInterestLink_CargoIsInPlace) {
    GameLogCounter logs(NetAllocator());
    PlacementLink link;
    LookFrom(link, 0.0);
    const ObjectHandle ship = link.server.Spawn(PlacedType(), false);
    const ObjectHandle cargo = AddSpatial(link, 0.0);
    const ObjectHandle lift = AddSpatial(link, 0.0);
    const ObjectHandle crate = AddSpatial(link, 0.0);
    const ObjectHandle platform = ArmOf(link.Server(), lift);
    FlagComponent(link.Server(), platform);
    AttachActor(link.Server(), cargo, RootOf(link.Server(), ship));
    AttachActor(link.Server(), crate, platform);
    for (const double x : {0.0, 600.0, 3'000.0, 300.0}) {
        MoveActor(link.Server(), ship, Vec3d(x, 0.0, 0.0));
        MoveComponent(link.Server(), platform, Vec3d(x, 0.0, 50.0));
        link.Settle(6);
        CHECK((x == 3'000.0 ? !IsThere(link, cargo) : link.Matches(cargo)));
        CHECK((link.Matches(lift) && link.MatchesPart(platform) && link.Matches(crate)));
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

} // namespace rocks::net::test::net_interest_link_tests_file
