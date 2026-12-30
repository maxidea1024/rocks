#include "NetPrefabCompanionTestSupport.h"

#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 딸린 Actor가 붙은 곳의 드문 경우다(Docs/Design/GameNetworking 6.59절): 서로의 component에 붙음,
// 이쪽 게임이 만든 고리, 이쪽에 늦게 생기는 루트.
namespace rocks::net::test::net_prefab_companion_link_tests_file {

using world_fixture::PlacedActor;
using world_fixture::PlacedArm;

namespace {

constexpr CrewMember Truck{.replicated = true};
constexpr CrewMember Loose[] = {Truck, {}, {}};
constexpr CrewMember Chain[] = {Truck, {.parent = 0}, {.parent = 1}};
constexpr CrewMember Fleet[] = {Truck, {.parent = 0}, {.parent = 0}, {.parent = 0}};

NetPlacementMode ModeOf(CrewLink& link, usize index) noexcept {
    return PlacementOf(link.server, link.There(index)).mode;
}

// 살아 있는 동안 이쪽 World에서 스스로 복제하지 않는 PlacedActor가 깨어나며 루트를 잃는다. 게임
// 코드가 루트를 뒤에 만드는 클래스를 흉내 낸다.
struct RootlessHere {
    RootlessHere() noexcept {
        PlacedActor::SetHook(
            [](PlacedActor& actor, PlacedActor::Moment moment, void*) noexcept {
                World& world = actor.GetWorld();
                return moment == PlacedActor::Moment::Awake && !world.HasAuthority() &&
                               !actor.Replication().enabled
                           ? world.DestroyComponent(actor.base.Handle())
                           : Result<void>::Success();
            },
            nullptr);
    }

    ~RootlessHere() {
        PlacedActor::SetHook(nullptr, nullptr);
    }

    RootlessHere(const RootlessHere&) = delete;
    RootlessHere& operator=(const RootlessHere&) = delete;
};

// 루트로 쓸 component를 더한다.
ObjectHandle GiveRoot(World& world, ObjectHandle actor) noexcept {
    auto root = world.AddComponent<PlacedArm>(actor);
    CHECK(root);
    if (!root) {
        return {};
    }

    CHECK(world.With<Actor>(
        actor, [&](Actor& value) noexcept { return value.SetRootComponent(root.Value()); }));
    return root.Value();
}

} // namespace

// 서로의 component에 붙은 둘은 서로가 먼저 생기기를 기다리지 않는다. 하나는 월드 자리로 간다.
TEST(NetPrefabCompanion_AttachedToEachOther) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(Loose);
    for (const bool late : {false, true}) {
        if (late) {
            link.Launch();
        }

        World& world = link.Server();
        const ObjectHandle left = ArmOf(world, link.There(1));
        const ObjectHandle right = ArmOf(world, link.There(2));
        DetachComponent(world, left);
        DetachComponent(world, right);
        AttachActor(world, link.There(1), right);
        AttachActor(world, link.There(2), left);
        link.Settle();
        CHECK((link.IsJoined(1) && link.IsJoined(2)));
        const bool leftFollows = ModeOf(link, 1) == NetPlacementMode::Attached;
        CHECK(leftFollows != (ModeOf(link, 2) == NetPlacementMode::Attached));
        // 한쪽을 떼면 다른 쪽은 바뀌지 않았어도 붙은 값으로 돌아간다.
        DetachActor(world, link.There(leftFollows ? 1 : 2));
        link.Settle();
        CHECK((link.HasSameParent(link.There(1)) && link.HasSameParent(link.There(2))));
        CHECK(ModeOf(link, leftFollows ? 2 : 1) == NetPlacementMode::Attached);
        DetachActor(world, link.There(leftFollows ? 2 : 1));
        link.Settle();
        CHECK((link.IsPlaced(1) && link.IsPlaced(2)));
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 보통의 Actor의 component가 딸린 것에 붙으면 월드 자리로 가고, 딸린 것이 움직이면 따라간다.
TEST(NetPrefabCompanion_CarriesReplicatedComponentsInWorldSpace) {
    CrewLink link;
    link.Open(Loose);
    World& world = link.Server();
    const ObjectHandle rider = link.Add();
    const ObjectHandle hand = AddArm(world, rider, RootOf(world, rider), Vec3d(5.0, 0.0, 0.0));
    link.Settle();
    AttachComponent(world, hand, ArmOf(world, link.There(1)));
    const auto same = [&]() noexcept {
        const ObjectHandle mine = link.RemoteOf(hand);
        const ObjectHandle parent = ParentOf(link.Client(), mine);
        return !mine.IsNull() && link.Client().GetOwningActor(parent) != link.Here(1) &&
               IsNear(ComponentLocationOf(link.Client(), mine), ComponentLocationOf(world, hand),
                      WorldTolerance);
    };
    link.Settle();
    CHECK(same());
    MoveActor(world, link.There(1), Vec3d(0.0, 0.0, 333.0));
    link.Settle();
    CHECK(same());
    REQUIRE(link.Client().DestroyActor(link.Here(1)));
    MoveActor(world, link.There(1), Vec3d(0.0, 0.0, -50.0));
    link.Settle();
    CHECK((same() && link.error == ErrorCode::None));
}

// 붙은 채 절대 플래그만 바뀌어도 다시 놓는다.
TEST(NetPrefabCompanion_AbsoluteFlagsArrive) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(Chain);
    World& world = link.Server();
    MoveActor(world, link.There(0), Vec3d(300.0, 40.0, 0.0));
    link.Settle();
    for (const bool absolute : {true, false}) {
        CHECK(world.With<SceneComponent>(RootOf(world, link.There(1)),
                                         [absolute](SceneComponent& root) noexcept {
                                             return root.SetAbsolute(absolute, absolute, false);
                                         }));
        link.Settle();
        CHECK((link.IsPlaced(1) && link.IsPlaced(2)));
        auto here = link.Client().With<SceneComponent>(
            RootOf(link.Client(), link.Here(1)),
            [](SceneComponent& root) noexcept { return root.IsAbsoluteLocation(); });
        CHECK((here && here.Value() == absolute));
    }

    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 이쪽 게임이 거꾸로 붙여 두었으면 서버가 정한 것이 이긴다. 딸린 것은 이쪽의 것이라 알리지 않는다.
TEST(NetPrefabCompanion_LoosensCyclesMadeHere) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(Loose);
    AttachActor(link.Client(), link.Here(2), ArmOf(link.Client(), link.Here(1)));
    link.Client().FlushDeferredEditEffects();
    AttachActor(link.Server(), link.There(1), ArmOf(link.Server(), link.There(2)));
    link.Settle();
    CHECK(link.HasSameParent(link.There(1)));
    CHECK(ParentOf(link.Client(), RootOf(link.Client(), link.Here(2))).IsNull());
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 한 frame에 여럿을 옮기면 이쪽이 하나씩 놓는 동안 서버에는 없던 고리가 잠깐 생긴다. 그것을 풀려고
// 뗀 딸린 것은 받은 값이 그대로여도 고리가 없어지면 다시 붙는다. 놓는 차례가 어떻든 같다.
TEST(NetPrefabCompanion_ReturnsAfterACycleMadeHere) {
    constexpr usize Orders[][3] = {{1, 2, 3}, {1, 3, 2}, {2, 1, 3},
                                   {2, 3, 1}, {3, 1, 2}, {3, 2, 1}};
    for (const auto& order : Orders) {
        CrewLink link;
        link.Open(Fleet);
        World& world = link.Server();
        const ObjectHandle truck = link.There(0);
        const ObjectHandle first = link.There(order[0]);
        const ObjectHandle second = link.There(order[1]);
        const ObjectHandle third = link.There(order[2]);
        AttachActor(world, second, ArmOf(world, third));
        link.Settle();
        AttachActor(world, third, ArmOf(world, first));
        link.Settle();
        REQUIRE((link.IsPlaced(1) && link.IsPlaced(2) && link.IsPlaced(3)));

        // second < third < first에서 third < first < second로 바꾼다.
        AttachActor(world, second, ArmOf(world, truck));
        AttachActor(world, first, ArmOf(world, second));
        link.Settle();
        CHECK((link.IsPlaced(1) && link.IsPlaced(2) && link.IsPlaced(3)));
        CHECK(link.error == ErrorCode::None);
    }
}

// 클라이언트에 없는 것에 붙이면 그때의 자리에 서고, 그것이 움직여도 따라가지 않는다. 떼거나 그런
// 다른 것에 옮겨 붙이면 그때의 자리로 간다.
TEST(NetPrefabCompanion_AttachedToWhatClientsDoNotHave) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(Loose);
    World& world = link.Server();
    ObjectHandle hidden[2];
    for (usize index = 0; index < 2; ++index) {
        auto made = world.SpawnActor<PlacedActor>();
        REQUIRE(made);
        hidden[index] = made.Value();
        MoveActor(world, hidden[index],
                  Vec3d(0.0, 0.0, 1'000.0 * (static_cast<double>(index) + 1.0)));
    }

    const auto stands = [&]() noexcept {
        link.Settle();
        CHECK(link.Remote(hidden[0]).IsNull());
        return link.IsPlaced(1);
    };
    AttachActor(world, link.There(1), ArmOf(world, hidden[0]));
    CHECK(stands());
    const Vec3d start = LocationOf(world, link.There(1));
    MoveActor(world, hidden[0], Vec3d(0.0, 500.0, 0.0));
    link.Settle();
    CHECK(IsNear(LocationOf(link.Client(), link.Here(1)), start, WorldTolerance));
    AttachActor(world, link.There(1), ArmOf(world, hidden[1]));
    CHECK(stands());
    MoveActor(world, hidden[1], Vec3d(0.0, 0.0, 3'000.0));
    DetachActor(world, link.There(1));
    CHECK(stands());
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 놓을 때 이쪽에 루트가 없으면 루트가 생긴 frame에 놓는다. 그 루트에 붙을 것도 그때 붙는다.
TEST(NetPrefabCompanion_PlacedOnceItHasARoot) {
    CrewLink link;
    link.Build(Chain);
    World& world = link.Server();
    {
        const RootlessHere rootless;
        link.Launch();
        AttachActor(world, link.There(2), RootOf(world, link.There(1)));
        link.Settle();
    }

    World& client = link.Client();
    REQUIRE((link.IsJoined(1) && link.IsJoined(2)));
    CHECK((RootOf(client, link.Here(1)).IsNull() && RootOf(client, link.Here(2)).IsNull()));
    link.Settle();
    const ObjectHandle feather = GiveRoot(client, link.Here(2));
    link.Settle();
    const ObjectHandle hat = GiveRoot(client, link.Here(1));
    link.Settle();
    CHECK(
        IsNear(ComponentLocationOf(client, hat), LocationOf(world, link.There(1)), WorldTolerance));
    CHECK(ParentOf(client, hat) == ArmOf(client, link.Here(0)));
    CHECK(IsNear(ComponentLocationOf(client, feather), LocationOf(world, link.There(2)),
                 WorldTolerance));
    CHECK(ParentOf(client, feather) == hat);
    // 놓은 뒤로는 이쪽의 것이다.
    MoveActor(client, link.Here(1), Vec3d(9.0, 9.0, 9.0));
    link.Settle();
    CHECK(IsNear(RelativeOf(client, hat).translation, Vec3d(9.0, 9.0, 9.0), LocalTolerance));
    CHECK(link.error == ErrorCode::None);
}

// 받은 부모의 루트가 이쪽에서 늦게 생겨도, 움직이지 않는 자식이 그때 붙는다.
TEST(NetTransform_ParentsMayGetTheirRootLater) {
    PlacementLink link;
    World& world = link.Server();
    World& client = link.Client();
    const ObjectHandle rider = link.Add();
    link.Settle();
    ObjectHandle carrier;
    {
        const RootlessHere rootless;
        carrier = link.Add();
        MoveActor(world, carrier, Vec3d(0.0, 70.0, 0.0));
        AttachActor(world, rider, RootOf(world, carrier));
        link.Settle();
    }

    const ObjectHandle mine = link.Remote(carrier);
    REQUIRE((link.client.IsLive(mine) && RootOf(client, mine).IsNull()));
    const ObjectHandle root = GiveRoot(client, mine);
    link.Settle();
    CHECK(IsNear(ComponentLocationOf(client, root), LocationOf(world, carrier), WorldTolerance));
    CHECK(ParentOf(client, RootOf(client, link.Remote(rider))) == root);
    CHECK(IsNear(LocationOf(client, link.Remote(rider)), LocationOf(world, rider), WorldTolerance));
    CHECK(link.error == ErrorCode::None);
}

} // namespace rocks::net::test::net_prefab_companion_link_tests_file
