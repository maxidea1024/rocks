#include "NetHostTextTestSupport.h"
#include "NetPrefabCompanionTestSupport.h"
#include "NetWorldLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <stdio.h>

// 딸린 Actor가 따를 것이 스스로 움직이지 않은 채 바뀌는 경우의 시험이다(Docs/Design/GameNetworking
// 6.59절의 "누가 받는가").
namespace rocks::net::test::net_prefab_companion_leader_tests_file {

using world_fixture::PlacedActor;

namespace {

constexpr CrewMember Truck{.replicated = true};
constexpr CrewMember Owned{.replicated = true, .filter = NetFilterKind::OwnerOnly};
constexpr CrewMember Pair[] = {Truck, {}};
constexpr CrewMember Attached[] = {Truck, {.parent = 0}};
constexpr CrewMember Loose[] = {Truck, {}, {}};
constexpr CrewMember OwnedLoose[] = {Owned, {.parent = 0}, {}};
constexpr CrewMember TwoTrucks[] = {Truck, Owned, {.parent = 0}, {.parent = 2}, {.parent = 3}};
// 2번은 서버에만 있다.
constexpr CrewMember OverHidden[] = {Truck, Owned, {.createOnClients = false}, {.parent = 2}};

// 패스 사이에 받는 연결을 맞추게 한다. 게임이 쓰지 않는 그룹을 없앤 것과 같다.
void FollowNow(CrewLink& link) noexcept {
    NetWorldReplication& replication = *link.server.replication;
    auto unused = replication.Replication().AddGroup("Unused");
    REQUIRE(unused);
    REQUIRE(replication.RemoveGroup(unused.Value()));
}

} // namespace

// 딸린 것의 루트가 아닌 component를 옮기면 거기에 붙은 것이 따를 것이 바뀐다.
TEST(NetPrefabCompanion_FollowsAMovedPart) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(TwoTrucks);
    World& world = link.Server();
    const ObjectHandle arm = ArmOf(world, link.There(2));
    const ObjectHandle root = RootOf(world, link.There(2));
    for (uint32 round = 0; round < 2; ++round) {
        CHECK((link.IsPlaced(2) && link.IsPlaced(3) && link.IsPlaced(4) && !link.IsJoined(1)));
        REQUIRE(AttachPart(world, arm, MountOf(world, link.There(1))));
        link.Settle();
        CHECK((link.IsPlaced(2) && !link.IsJoined(3) && !link.IsJoined(4)));
        CHECK((link.HasLeadersAudience(link.There(3)) && link.HasLeadersAudience(link.There(4))));

        // 떼면 위에 아무것도 없으므로 자기 것을 쓴다.
        DetachPart(world, arm);
        link.Settle();
        CHECK((link.IsJoined(2) && link.IsJoined(3) && link.IsJoined(4)));
        REQUIRE(AttachPart(world, arm, MountOf(world, link.There(1))));
        link.Settle();
        CHECK((!link.IsJoined(3) && !link.IsJoined(4)));
        REQUIRE(AttachPart(world, arm, root));
        link.Settle();
    }

    // 옮긴 것이 없어져 고아가 되어도 그렇다.
    REQUIRE(AttachPart(world, arm, MountOf(world, link.There(1))));
    link.Settle();
    CHECK(!link.IsJoined(3));
    REQUIRE(world.DestroyActor(link.There(1)));
    link.Settle();
    CHECK((link.IsJoined(3) && link.IsJoined(4)));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 등록을 기다리는 것에 함께 매달렸다가 풀리면, 받는 연결이 그대로인 것에 붙은 것도 다시 정한다.
TEST(NetPrefabCompanion_LeavesAPendingLeaderTogether) {
    enum class End : uint8 {
        Detached,
        Destroyed,
        Moved,
        Registered
    };
    for (const End end : {End::Detached, End::Destroyed, End::Moved, End::Registered}) {
        GameLogCounter logs(NetAllocator());
        CrewLink link;
        link.Open(OwnedLoose);
        World& world = link.Server();
        const ObjectHandle other = link.Add();
        const ObjectHandle late = link.server.SpawnDeferred(ObjectTypeIdOf<PlacedActor>(), true);
        AttachActor(world, link.There(2), ArmOf(world, late));
        AttachActor(world, link.There(1), ArmOf(world, link.There(2)));
        link.Settle();
        // 아직 모르므로 둘 다 앞의 것을 둔다.
        CHECK((!link.IsJoined(1) && link.IsJoined(2)));
        if (end == End::Detached) {
            DetachActor(world, link.There(2));
        } else if (end == End::Destroyed) {
            REQUIRE(world.DestroyActor(late));
        } else if (end == End::Moved) {
            AttachActor(world, link.There(2), ArmOf(world, other));
        } else {
            REQUIRE(world.FinishSpawning(late));
        }

        link.Settle();
        CHECK((link.IsPlaced(1) && link.IsPlaced(2)));
        CHECK((link.HasLeadersAudience(link.There(1)) && link.HasLeadersAudience(link.There(2))));
        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// 패스 사이에 한 번 맞춘 뒤 같은 프레임에 사이의 것이 또 옮겨 가도 마지막 것을 따른다.
TEST(NetPrefabCompanion_FollowsTheLastMoveOfAFrame) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(OverHidden);
    World& world = link.Server();
    CHECK((link.IsJoined(0) && !link.IsJoined(1) && link.IsJoined(3)));
    for (uint32 round = 0; round < 3; ++round) {
        AttachActor(world, link.There(2), ArmOf(world, link.There(0)));
        FollowNow(link);
        AttachActor(world, link.There(2), ArmOf(world, link.There(1)));
        link.server.Send();
        CHECK(!link.server.Reaches(link.connection, link.There(1)));
        CHECK(link.HasLeadersAudience(link.There(3)));
        link.Settle();
        CHECK(!link.IsJoined(3));
        // 거꾸로도 그렇다.
        AttachActor(world, link.There(2), ArmOf(world, link.There(1)), "Grip");
        FollowNow(link);
        AttachActor(world, link.There(2), ArmOf(world, link.There(0)));
        link.Settle();
        CHECK((link.IsPlaced(3) && link.HasLeadersAudience(link.There(3))));
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 번호가 없을 때 딸린 것의 복제를 켜면 번호가 날 때까지 딸린 것으로 남는다. 끝내고 거절하면
// 있던 것까지 잃는다.
TEST(NetPrefabCompanion_TurnedOnWithoutANumberWaits) {
    enum class End : uint8 {
        Freed,
        TurnedOff,
        Destroyed
    };
    for (const End end : {End::Freed, End::TurnedOff, End::Destroyed}) {
        // 0번은 쓰지 않는다. 인스턴스의 둘과 filler로 찬다.
        CrewLink link(true, NetServerReplicationDesc{.maxObjects = 4});
        link.Open(Attached);
        const ObjectHandle filler = link.Add();
        link.Settle();
        CHECK((link.IsPlaced(1) && link.Matches(filler)));
        GameLogCounter logs(NetAllocator());
        const NetObjectId before = link.IdOf(1);
        REQUIRE(link.server.SetReplicated(link.There(1), true));
        link.Settle();
        CHECK((link.IdOf(1) == before && link.IsCompanion(1) && link.IsPlaced(1)));
        CHECK((logs.errors == 0 && logs.warnings == 1));
        if (end == End::Destroyed) {
            REQUIRE(link.Server().DestroyActor(link.There(1)));
            link.Settle();
            CHECK((!link.IsJoined(1) && link.Matches(filler)));
        } else if (end == End::TurnedOff) {
            // 바꿔 등록한 뒤에 끈 것과 같다.
            REQUIRE(link.server.SetReplicated(link.There(1), false));
            link.Settle();
            CHECK((!link.server.Has(link.There(1)) && !link.IsJoined(1)));
        } else {
            REQUIRE(link.Server().DestroyActor(filler));
            link.Settle();
            CHECK((link.server.Has(link.There(1)) && !link.IsCompanion(1)));
            CHECK(link.Matches(link.There(1)));
        }

        CHECK((logs.errors == 0 && logs.warnings == 1 && link.error == ErrorCode::None));
    }
}

// 딸린 뚜껑이 먼저 와도 상자부터 등록한다. 번호가 하나뿐이면 뚜껑이 기다린다.
TEST(NetPrefabCompanion_RegistersTheTopFirst) {
    // 0번은 쓰지 않는다. 트럭, filler, 상자로 찬다.
    CrewLink link(true, NetServerReplicationDesc{.maxObjects = 4});
    link.Build(Loose);
    const ObjectHandle filler = link.Add();
    link.Settle();
    NetWorldReplication& replication = *link.server.replication;
    auto group = replication.Replication().AddGroup("Crate");
    REQUIRE(group);
    link.Launch();
    const ObjectHandle lid = link.There(1);
    const ObjectHandle crate = link.There(2);
    AttachActor(link.Server(), lid, ArmOf(link.Server(), crate));
    REQUIRE(replication.SetActorGroup(crate, group.Value()));
    link.Settle();
    CHECK((link.IsCompanion(2) && link.IdOf(1).IsNull()));
    CHECK((!link.IsJoined(1) && !link.IsJoined(2)));
    REQUIRE(link.Server().DestroyActor(filler));
    link.Settle();
    CHECK((link.IsCompanion(1) && !link.IsJoined(1) && !link.IsJoined(2)));
    REQUIRE(replication.Replication().SetGroupMember(group.Value(), link.connection, true));
    link.Settle();
    CHECK((link.IsPlaced(1) && link.IsPlaced(2) && link.error == ErrorCode::None));
}

// 어느 할당이 실패해도 뚜껑이 상자보다 먼저 나가지 않는다.
TEST(NetPrefabCompanion_NeverPrecedesTheTop) {
    uint32 failures = 0;
    bool failed = true;
    for (uint64 attempt = 1; failed; ++attempt) {
        REQUIRE(attempt < 10'000);
        CrewLink link;
        link.Build(Loose);
        NetWorldReplication& replication = *link.server.replication;
        auto group = replication.Replication().AddGroup("Crate");
        REQUIRE(group);
        link.Launch();
        AttachActor(link.Server(), link.There(1), ArmOf(link.Server(), link.There(2)));
        REQUIRE(replication.SetActorGroup(link.There(2), group.Value()));
        link.server.failing.FailOnAttempt(attempt);
        for (uint32 step = 0; step < 5; ++step) {
            link.server.Frame();
            (void)link.Exchange();
            if (step == 0) {
                failed = link.server.failing.Attempts() >= attempt;
                failures += failed ? 1 : 0;
                link.server.failing.DisableFailure();
            }

            CHECK(!link.server.Reaches(link.connection, link.There(1)));
            CHECK(!link.server.Reaches(link.connection, link.There(2)));
        }

        CHECK((link.IsCompanion(1) && link.IsCompanion(2) && link.error == ErrorCode::None));
    }

    CHECK(failures > 0);
}

// 붙은 뒤에 그 레벨이 거절되면 기다리기를 그만둔다. 끈 채 놓였다가 그사이 켠 것도 그렇다.
TEST(NetPrefabCompanion_LeavesALevelRefusedLater) {
    for (const uint32 member : {LevelPlain, LevelDormant}) {
        GameLogCounter logs(NetAllocator());
        CrewLink link;
        SavedLevel first(link.server.allocator, link.server.types, nullptr, nullptr);
        SavedLevel again(link.server.allocator, link.server.types, nullptr, nullptr, 2);
        link.Open(OwnedLoose);
        World& world = link.Server();
        CHECK((link.IsCompanion(1) && !link.IsJoined(1)));

        // 적을 메모리가 없어 다음 패스가 레벨을 찾는다. 그사이 같은 레벨이 먼저 등록된다.
        link.server.failing.FailFromAttempt(1);
        REQUIRE(!again.Open(world, link.server.types).IsNull());
        CHECK(link.server.failing.Attempts() > 0);
        link.server.failing.DisableFailure();
        REQUIRE(!first.Open(world, link.server.types).IsNull());
        const ObjectHandle placed = world.FindActorByEntityId(again.entities[member]);
        REQUIRE(!placed.IsNull());
        if (member == LevelDormant) {
            REQUIRE(link.server.SetReplicated(placed, true));
        }

        AttachActor(world, link.There(1), ArmOf(world, placed));
        const uint32 told = logs.errors;
        FollowNow(link);
        CHECK((!link.server.Has(placed) && logs.errors == told));
        link.Settle();
        CHECK((!link.server.Has(placed) && logs.errors == told + 1));
        CHECK((link.IsCompanion(1) && link.IsPlaced(1) && link.error == ErrorCode::None));
    }
}

// 레벨에 놓인 것에 붙으면 범위에서 나가도 남는 것까지 따른다. 떼면 자기 것으로 돌아가 없어지고,
// 레벨이 내려가도 남은 것이 자기 것을 쓴다.
TEST(NetPrefabCompanion_FollowsAPlacedActor) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(Pair);
    SavedLevel saved(link.server.allocator, link.server.types, nullptr, nullptr);
    World& world = link.Server();
    const ObjectHandle level = saved.Open(world, link.server.types);
    const ObjectHandle mine = saved.Open(link.Client(), link.client.types);
    REQUIRE((!level.IsNull() && !mine.IsNull()));
    link.Settle();
    const ObjectHandle placed = world.FindActorByEntityId(saved.entities[LevelPlain]);
    const ObjectHandle wall = link.There(1);
    REQUIRE((!placed.IsNull() && !link.Remote(placed).IsNull()));
    AttachActor(world, wall, ArmOf(world, placed));
    link.Settle();
    CHECK((link.IsPlaced(1) && link.HasLeadersAudience(wall)));

    // 부모처럼 멈춘 채 남는다.
    REQUIRE(link.server.Configure(wall, NetFilterKind::OwnerOnly, false));
    REQUIRE(link.server.Configure(placed, NetFilterKind::OwnerOnly, false));
    link.Settle();
    CHECK((link.IsJoined(1) && link.HasLeadersAudience(wall)));
    DetachActor(world, wall);
    link.Settle();
    CHECK(!link.IsJoined(1));

    AttachActor(world, wall, ArmOf(world, placed));
    REQUIRE(link.server.Configure(placed, NetFilterKind::Always, false));
    link.Settle();
    CHECK(link.IsPlaced(1));
    REQUIRE((world.DestroyLevel(level) && link.Client().DestroyLevel(mine)));
    link.Settle();
    CHECK((link.IsCompanion(1) && !link.IsJoined(1)));
    REQUIRE(link.server.Configure(wall, NetFilterKind::Always, false));
    link.Settle();
    CHECK((link.IsPlaced(1) && link.error == ErrorCode::None));
    // 실행 중에 올린 레벨이라 갖지 않은 연결이 있을 수 있다고 한 번 알린다.
    CHECK((logs.errors == 0 && logs.warnings == 1));
    CHECK(Has(StringView(logs.last), "streaming level"));
}

// 등록을 기다리는 것에 붙은 것이 앞의 그룹을 지키는 동안에는 그 그룹을 없앨 수 없다.
TEST(NetPrefabCompanion_HoldsTheGroupWhileItWaits) {
    CrewLink link;
    link.Open(Attached);
    World& world = link.Server();
    NetWorldReplication& replication = *link.server.replication;
    auto group = replication.Replication().AddGroup("Crew");
    REQUIRE(group);
    REQUIRE(replication.SetActorGroup(link.There(0), group.Value()));
    link.Settle();
    CHECK((!link.IsJoined(0) && !link.IsJoined(1)));
    const ObjectHandle late = link.server.SpawnDeferred(ObjectTypeIdOf<PlacedActor>(), true);
    AttachActor(world, link.There(1), ArmOf(world, late));
    REQUIRE(replication.SetActorGroup(link.There(0), NetGroupId{}));
    link.Settle();
    CHECK((link.IsJoined(0) && !link.IsJoined(1)));
    CHECK(replication.RemoveGroup(group.Value()).Error() == ErrorCode::Busy);
    REQUIRE(world.FinishSpawning(late));
    link.Settle();
    CHECK(replication.RemoveGroup(group.Value()));
    CHECK((link.IsPlaced(1) && link.error == ErrorCode::None));
}

} // namespace rocks::net::test::net_prefab_companion_leader_tests_file
