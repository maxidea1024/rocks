#include "NetPrefabCompanionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Rotator.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>
#include <stdio.h>

// 딸린 Actor가 붙은 곳과 받는 연결의 시험이다(Docs/Design/GameNetworking 6.59절).
namespace rocks::net::test::net_prefab_companion_place_tests_file {

namespace {

constexpr CrewMember Truck{.replicated = true};
// 2번은 딸린 것에 붙은 딸린 것이다.
constexpr CrewMember Tower[] = {Truck, {.parent = 0}, {.parent = 1}};
constexpr CrewMember WithSocket[] = {Truck, {.parent = 0, .socket = "Grip"}};
// 1번은 서버에만 있다.
constexpr CrewMember OverHidden[] = {Truck, {.parent = 0, .createOnClients = false}, {.parent = 1}};
constexpr CrewMember TwoTrucks[] = {Truck, Truck, {.parent = 0}, {.parent = 2}};
// 3번이 0번과 이어지는 길에 딸린 것 둘이 있다.
constexpr CrewMember Chain[] = {Truck, {.parent = 0}, {.parent = 1}, {.parent = 2}};
constexpr CrewMember Loose[] = {Truck, {}, {}};

bool AllPlaced(CrewLink& link) noexcept {
    bool same = true;
    for (usize index = 0; index < link.size; ++index) {
        same = (link.IsCompanion(index) ? link.IsPlaced(index) : link.Matches(link.There(index))) &&
               same;
    }

    return same;
}

// 이쪽에 있는 모든 딸린 것이 처음부터 붙은 채인지다. 서버의 부모가 여기 있어야 맞다.
bool NoneDangles(CrewLink& link, usize from) noexcept {
    bool same = true;
    for (usize index = from; index < link.size; ++index) {
        const ObjectHandle mine = link.Here(index);
        same = same && (!link.client.IsLive(mine) ||
                        !ParentOf(link.Client(), RootOf(link.Client(), mine)).IsNull());
    }

    return same;
}

uint8 FollowsOf(CrewLink& link, usize index) noexcept {
    return PlacementOf(link.server, link.There(index)).follows;
}

void TurnActor(World& world, ObjectHandle actor, double yaw) noexcept {
    CHECK(world.With<SceneComponent>(RootOf(world, actor), [yaw](SceneComponent& scene) noexcept {
        return scene.SetRelativeRotation(Rotator<double>(0.0, yaw, 0.0).ToQuaternion());
    }));
}

} // namespace

// 붙은 채 만든 것은 부모를 따라 움직인다. 딸린 것에 붙은 딸린 것과 socket도 그렇다.
TEST(NetPrefabCompanion_AttachedFromTheStart) {
    for (const bool socket : {false, true}) {
        GameLogCounter logs(NetAllocator());
        CrewLink link;
        if (socket) {
            link.Open(WithSocket);
        } else {
            link.Open(Tower);
        }

        CHECK(AllPlaced(link));
        MoveActor(link.Server(), link.There(0), Vec3d(500.0, 20.0, 3.0));
        TurnActor(link.Server(), link.There(0), 70.0);
        link.Settle();
        CHECK(AllPlaced(link));
        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// 서버에서 돌거나 움직이기만 하는 동안에는 아무것도 보내지 않는다.
TEST(NetPrefabCompanion_MovingSendsNothing) {
    CrewLink link;
    link.Open(Tower);
    link.Settle(5);
    HeldPacket idle;
    link.server.Frame();
    link.Hold(idle);
    (void)link.Resolve(idle, true);
    const uint8 follows = FollowsOf(link, 1);
    const uint8 second = FollowsOf(link, 2);
    for (uint32 step = 0; step < 6; ++step) {
        TurnActor(link.Server(), link.There(1), 15.0 * step);
        MoveActor(link.Server(), link.There(2), Vec3d(0.0, 1.0 * step, 0.0));
        link.server.Frame();
        HeldPacket packet;
        link.Hold(packet);
        CHECK(packet.writer.Body().Size() == idle.writer.Body().Size());
        (void)link.Resolve(packet, true);
    }

    CHECK((FollowsOf(link, 1) == follows && FollowsOf(link, 2) == second));
}

// 실행 중에 붙이고, 옮겨 붙이고, 뗀 것이 한 번씩 간다. 하나씩 잃어도 마지막 것이 된다.
TEST(NetPrefabCompanion_ReattachesAtRunTime) {
    for (uint32 lost = 0; lost < 6; ++lost) {
        GameLogCounter logs(NetAllocator());
        CrewLink link;
        link.Open(TwoTrucks);
        CHECK(AllPlaced(link));
        const auto step = [&](uint32 number) noexcept {
            link.server.Frame();
            HeldPacket packet;
            link.Hold(packet);
            (void)link.Resolve(packet, number != lost);
            link.client.receiver->Settle(nullptr, link.client.nowNs);
            CHECK((number == lost || AllPlaced(link)));
        };
        World& world = link.Server();
        AttachActor(world, link.There(2), ArmOf(world, link.There(1)));
        step(0);
        MoveActor(world, link.There(2), Vec3d(3.0, 4.0, 5.0));
        AttachActor(world, link.There(2), MountOf(world, link.There(1)), "Grip");
        step(1);
        DetachActor(world, link.There(2));
        step(2);
        AttachActor(world, link.There(3), RootOf(world, link.There(0)));
        step(3);
        AttachActor(world, link.There(2), ArmOf(world, link.There(3)));
        step(4);
        AttachActor(world, link.There(3), RootOf(world, link.There(1)));
        MoveActor(world, link.There(1), Vec3d(0.0, 0.0, 90.0));
        step(5);
        link.Settle();
        CHECK(AllPlaced(link));
        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// prefab과 관계없는 복제하는 Actor에도, 실행 중에 더한 component에도 붙는다.
TEST(NetPrefabCompanion_AttachesToOtherActors) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(Loose);
    World& world = link.Server();
    const ObjectHandle other = link.Add();
    AttachActor(world, link.There(1), ArmOf(world, other));
    link.Settle();
    CHECK(AllPlaced(link));
    const ObjectHandle late = AddArm(world, other, RootOf(world, other), Vec3d(0.0, 60.0, 0.0));
    AttachActor(world, link.There(1), late);
    link.Settle();
    CHECK(AllPlaced(link));
    // 붙은 component를 없애면 엔진이 그 위로 옮긴다. 다시 더해 붙이면 번호가 다르다.
    REQUIRE(world.DestroyComponent(late));
    link.Settle();
    CHECK(AllPlaced(link));
    const ObjectHandle again = AddArm(world, other, RootOf(world, other), Vec3d(0.0, 60.0, 0.0));
    AttachActor(world, link.There(1), again);
    link.Settle();
    CHECK(AllPlaced(link));
    REQUIRE(world.DestroyActor(other));
    link.Settle();
    CHECK(AllPlaced(link));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 부모가 없어지거나, 부모의 복제가 켜지거나, 같은 프레임에 껐다 켜져 번호가 바뀌어도 따라간다.
TEST(NetPrefabCompanion_FollowsAChangedParent) {
    enum class Change : uint8 {
        Destroyed,
        TurnedOn,
        Renumbered,
        TurnedOff
    };
    for (const Change change :
         {Change::Destroyed, Change::TurnedOn, Change::Renumbered, Change::TurnedOff}) {
        for (const bool loses : {false, true}) {
            GameLogCounter logs(NetAllocator());
            CrewLink link;
            link.Open(Chain);
            CHECK(AllPlaced(link));
            const usize parent = change == Change::TurnedOn ? 1 : 0;
            const ObjectHandle hat = link.Here(2);
            if (change == Change::Destroyed) {
                REQUIRE(link.Server().DestroyActor(link.There(0)));
            } else {
                CHECK(link.server.SetReplicated(link.There(parent), change == Change::TurnedOn));
            }

            if (change == Change::Renumbered) {
                CHECK(link.server.SetReplicated(link.There(0), true));
            }

            link.server.Frame();
            if (loses) {
                HeldPacket packet;
                link.Hold(packet);
                (void)link.Resolve(packet, false);
            }

            link.Settle();
            for (const usize index : {1, 2, 3}) {
                CHECK((link.IsCompanion(index) ? link.IsPlaced(index)
                                               : link.Matches(link.There(index))));
            }

            CHECK(link.Here(2) == hat);
            if (change == Change::TurnedOn || change == Change::Renumbered) {
                MoveActor(link.Server(), link.There(parent), Vec3d(-40.0, 0.0, 0.0));
                link.Settle();
                CHECK(AllPlaced(link));
            }

            CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
        }
    }
}

// 필터와 그룹은 위의 복제하는 것을 따른다. 바뀔 때 세 단계로 붙은 것이 한 번도 떨어지지 않는다.
TEST(NetPrefabCompanion_FollowsTheAudience) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(Chain);
    auto group = link.server.Server().AddGroup("Crew");
    REQUIRE(group);
    CHECK(link.server.Server().SetGroupMember(group.Value(), link.connection, true));
    NetObjectId ids[MaxCrew];
    for (usize index = 0; index < link.size; ++index) {
        ids[index] = link.IdOf(index);
    }

    const auto step = [&](bool visible) noexcept {
        for (uint32 count = 0; count < 3; ++count) {
            CHECK(link.Step());
            CHECK(NoneDangles(link, 1));
        }

        for (usize index = 0; index < link.size; ++index) {
            CHECK(link.IdOf(index) == ids[index]);
            CHECK(link.server.Reaches(link.connection, link.There(index)) == visible);
            CHECK(link.IsJoined(index) == visible);
        }

        CHECK((!visible || AllPlaced(link)));
    };
    step(true);
    // 받는 연결이 그대로인 바뀜에는 이쪽의 것이 그대로다.
    const ObjectHandle hat = link.Here(3);
    CHECK(link.server.replication->SetActorGroup(link.There(0), group.Value()));
    step(true);
    CHECK(link.Here(3) == hat);
    for (const bool visible : {false, true}) {
        CHECK(link.server.Server().SetGroupMember(group.Value(), link.connection, visible));
        step(visible);
    }

    CHECK(link.server.replication->SetActorGroup(link.There(0), NetGroupId{}));
    step(true);
    for (uint32 round = 0; round < 2; ++round) {
        CHECK(link.server.Configure(link.There(0), NetFilterKind::OwnerOnly, false));
        step(false);
        CHECK(link.server.Configure(link.There(0), NetFilterKind::Always, false));
        step(true);
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 다른 필터의 트럭으로 옮겨 붙으면, 거기에 붙은 딸린 것도 같은 패스에 따라간다.
TEST(NetPrefabCompanion_MovesBetweenAudiences) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(TwoTrucks);
    CHECK(link.server.Configure(link.There(1), NetFilterKind::OwnerOnly, false));
    link.Settle();
    CHECK((!link.IsJoined(1) && link.IsPlaced(2) && link.IsPlaced(3)));
    for (uint32 round = 0; round < 3; ++round) {
        AttachActor(link.Server(), link.There(2), ArmOf(link.Server(), link.There(1)));
        CHECK(link.Step());
        CHECK((!link.server.Reaches(link.connection, link.There(2)) &&
               !link.server.Reaches(link.connection, link.There(3))));
        link.Settle();
        CHECK((!link.IsJoined(2) && !link.IsJoined(3)));
        AttachActor(link.Server(), link.There(2), ArmOf(link.Server(), link.There(0)));
        for (uint32 step = 0; step < 3; ++step) {
            CHECK((link.Step() && NoneDangles(link, 2)));
        }

        CHECK((link.IsPlaced(2) && link.IsPlaced(3)));
    }

    // 숨은 부모가 없어지면 자기 값으로 돌아가 보인다.
    AttachActor(link.Server(), link.There(2), ArmOf(link.Server(), link.There(1)));
    link.Settle();
    REQUIRE(link.Server().DestroyActor(link.There(1)));
    link.Settle();
    CHECK((link.IsPlaced(2) && link.IsPlaced(3)));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 나갔다 바로 돌아올 때 트럭의 파괴만 닿으면, 남아 있던 것이 새 트럭에 붙는다. 어느 패킷을 잃어도
// 끝은 같다.
TEST(NetPrefabCompanion_LeavesAndReturnsWithLoss) {
    RandomStream random(0x434f4d50);
    for (uint32 round = 0; round < 200; ++round) {
        GameLogCounter logs(NetAllocator());
        CrewLink link;
        link.Open(Chain);
        link.loss = &random;
        link.lossPercent = 50;
        for (uint32 change = 0; change < 6; ++change) {
            const bool hides = change % 2 == 0;
            CHECK(link.server.Configure(
                link.There(0), hides ? NetFilterKind::OwnerOnly : NetFilterKind::Always, false));
            const uint32 steps = 1 + random.NextUInt32Below(2);
            for (uint32 step = 0; step < steps; ++step) {
                CHECK(link.Step());
            }
        }

        link.Settle(5);
        if (!AllPlaced(link) || !IsQuiet(logs) || link.error != ErrorCode::None) {
            printf("  round %u: error %u, %s\n", round, static_cast<uint32>(link.error), logs.last);
            CHECK(false);
        }
    }
}

// 범위 밖에서 여덟 번 옮겨 붙으면 바뀐 횟수가 앞과 같은 숫자가 된다.
TEST(NetPrefabCompanion_CounterWrapsOutOfScope) {
    CrewLink link;
    link.Open(TwoTrucks);
    const uint8 before = FollowsOf(link, 2);
    // 이쪽에 남겨 둔 채 나가게 한다.
    for (const usize index : {0, 1}) {
        CHECK(link.server.Configure(link.There(index), NetFilterKind::Always, true));
        CHECK(link.server.Configure(link.There(index), NetFilterKind::OwnerOnly, true));
    }

    link.Settle();
    REQUIRE((link.IsJoined(2) && link.server.Server().RecordState(link.connection, link.IdOf(2)) ==
                                     NetRecordState::Paused));
    uint32 changes = 0;
    do {
        const usize truck = changes % 2 == 0 ? 1 : 0;
        const ObjectHandle to = changes == 7 ? MountOf(link.Server(), link.There(1))
                                             : ArmOf(link.Server(), link.There(truck));
        AttachActor(link.Server(), link.There(2), to);
        link.Settle(1);
        ++changes;
    } while (changes < 8);
    CHECK(FollowsOf(link, 2) == before);
    for (const usize index : {0, 1}) {
        CHECK(link.server.Configure(link.There(index), NetFilterKind::Always, false));
    }

    link.Settle();
    CHECK(AllPlaced(link));
    CHECK(link.error == ErrorCode::None);
}

// 트럭을 클라이언트에 남기며 끝내면 붙은 것도 붙은 채로 함께 남는다. 다시 켠 트럭에 옛것이 딸려
// 가지 않는다.
TEST(NetPrefabCompanion_StaysOnAParentLeftBehind) {
    for (const bool announced : {true, false}) {
        GameLogCounter logs(NetAllocator());
        CrewLink link;
        link.Open(Chain);
        ObjectHandle mine[MaxCrew];
        for (usize index = 0; index < link.size; ++index) {
            mine[index] = link.Here(index);
        }

        MoveActor(link.Server(), link.There(0), Vec3d(0.0, 0.0, 250.0));
        if (announced) {
            link.Settle();
        }

        CHECK(link.server.Stop(link.There(0), true));
        link.Settle();
        for (usize index = 0; index < link.size; ++index) {
            CHECK(link.IdOf(index).IsNull());
            CHECK((link.client.IsLive(mine[index]) &&
                   link.client.receiver->Find(mine[index]).IsNull()));
            CHECK((index == 0 || ParentOf(link.Client(), RootOf(link.Client(), mine[index])) ==
                                     ArmOf(link.Client(), mine[index - 1])));
            CHECK(IsNear(LocationOf(link.Client(), mine[index]),
                         LocationOf(link.Server(), link.There(index)), WorldTolerance));
        }

        CHECK(link.server.SetReplicated(link.There(0), true));
        link.Settle();
        CHECK((link.Matches(link.There(0)) && link.IdOf(1).IsNull() && link.IdOf(2).IsNull()));
        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// 아직 등록하지 않은 후보도 함께 끝낸다. 두면 붙을 곳을 잃은 채 생긴다.
TEST(NetPrefabCompanion_StoppingAlsoDropsCandidates) {
    CrewLink link;
    link.Build(Chain);
    link.Launch();
    link.server.Frame();
    CHECK((!link.IdOf(0).IsNull() && link.IdOf(1).IsNull()));
    CHECK(link.server.Stop(link.There(0), true));
    link.Settle();
    for (usize index = 0; index < link.size; ++index) {
        CHECK(link.IdOf(index).IsNull());
    }

    CHECK((CountPlaced(link.Client()) == 0 && CountPlaced(link.Server()) == link.size));
    CHECK(link.error == ErrorCode::None);
}

// 서버에만 있는 것이나 복제하지 않는 component를 사이에 두고 붙은 것도 트럭을 따른다.
TEST(NetPrefabCompanion_SkipsWhatClientsDoNotHave) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(OverHidden);
    CHECK((link.IdOf(1).IsNull() && link.IsPlaced(2)));
    CHECK(!ParentOf(link.Client(), RootOf(link.Client(), link.Here(2))).IsNull());
    const auto drive = [&](double x) noexcept {
        MoveActor(link.Server(), link.There(0), Vec3d(x, 0.0, 0.0));
        TurnActor(link.Server(), link.There(0), x);
        link.Settle();
        return link.Matches(link.There(0)) && link.IsPlaced(2);
    };
    CHECK(drive(35.0));
    World& world = link.Server();
    const ObjectHandle hidden =
        AddArm(world, link.There(0), RootOf(world, link.There(0)), Vec3d(0.0, 0.0, 12.0), false);
    AttachActor(world, link.There(2), hidden);
    link.Settle();
    CHECK(link.IsPlaced(2));
    CHECK(drive(80.0));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 스스로 복제하는 것이 딸린 것에 붙으면 월드 자리로 간다. 딸린 것은 두 쪽에서 저마다 움직인다.
TEST(NetPrefabCompanion_CarriesReplicatedActorsInWorldSpace) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(Loose);
    World& world = link.Server();
    const ObjectHandle rider = link.Add();
    AttachActor(world, rider, ArmOf(world, link.There(1)));
    link.Settle();
    CHECK(PlacementOf(link.server, rider).mode == NetPlacementMode::World);
    CHECK(link.Matches(rider));
    MoveActor(world, link.There(1), Vec3d(0.0, 0.0, 333.0));
    link.Settle();
    CHECK(link.Matches(rider));
    // 붙은 채로 딸린 것의 복제를 켜면 그때부터 상대 자리로 간다.
    CHECK(link.server.SetReplicated(link.There(1), true));
    link.Settle();
    CHECK(PlacementOf(link.server, rider).mode == NetPlacementMode::Attached);
    CHECK((link.Matches(rider) && link.Matches(link.There(1))));
    // 이쪽이 이미 없앤 딸린 것에 붙어도 제자리에 온다.
    REQUIRE(link.Client().DestroyActor(link.Here(2)));
    link.Settle();
    const ObjectHandle late = link.Add();
    AttachActor(world, late, ArmOf(world, link.There(2)));
    link.Settle();
    CHECK(link.Matches(late));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 이쪽이 없앤 딸린 것에 딸린 것이 옮겨 붙으면, 있던 것은 그 자리에 두고 다음 부모를 따른다.
TEST(NetPrefabCompanion_ParentDestroyedHere) {
    CrewLink link;
    link.Open(Loose);
    World& world = link.Server();
    REQUIRE(link.Client().DestroyActor(link.Here(1)));
    link.Settle();
    AttachActor(world, link.There(2), ArmOf(world, link.There(1)));
    link.Settle();
    CHECK(link.IsJoined(2));
    AttachActor(world, link.There(2), ArmOf(world, link.There(0)));
    link.Settle();
    CHECK(link.IsPlaced(2));
    CHECK(link.error == ErrorCode::None);
}

// 부모를 이쪽이 이미 없앴으면 새로 온 것은 시작하지 않고 기다린다. 서버가 옮겨 붙이면 시작한다.
TEST(NetPrefabCompanion_NewOneOnAParentDestroyedHere) {
    CrewLink link;
    link.Open(Loose);
    World& world = link.Server();
    const ObjectHandle wall = link.There(1);
    REQUIRE(link.Client().DestroyActor(link.Here(1)));
    link.Settle();
    link.Launch();
    AttachActor(world, link.There(2), ArmOf(world, wall));
    link.Settle();
    auto state = link.Client().GetActorState(link.Here(2));
    CHECK((link.IsCompanion(2) && state && state.Value() == ActorState::Constructed));
    CHECK((link.IsPlaced(1) && link.Matches(link.There(0))));
    AttachActor(world, link.There(2), ArmOf(world, link.There(0)));
    link.Settle();
    state = link.Client().GetActorState(link.Here(2));
    CHECK((state && state.Value() == ActorState::Playing && link.IsPlaced(2)));
    CHECK(link.error == ErrorCode::None);
}

// 움직이지 않는 것으로 저장한 딸린 것도 붙고 제자리에 온다.
TEST(NetPrefabCompanion_StaticMembers) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Build(Tower);
    const auto freeze = [](World& world, ObjectHandle actor) noexcept {
        for (const ObjectHandle part :
             {RootOf(world, actor), ArmOf(world, actor), MountOf(world, actor)}) {
            CHECK(world.With<SceneComponent>(part, [](SceneComponent& scene) noexcept {
                scene.SetMobility(ComponentMobility::Static);
            }));
        }
    };
    for (const usize index : {0, 1, 2}) {
        freeze(link.Source(), link.authored[index]);
    }

    link.Publish(Crew, Span<const ObjectHandle>(link.authored, link.size));
    SpawnPrefabParams params;
    params.transform.translation = Vec3d(40.0, -30.0, 20.0);
    link.Launch(params);
    link.Settle();
    CHECK((link.IsPlaced(1) && link.IsPlaced(2)));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

} // namespace rocks::net::test::net_prefab_companion_place_tests_file
