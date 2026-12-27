#include "NetHostTextTestSupport.h"
#include "NetPrefabCompanionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 딸린 Actor가 붙은 Actor를 클라이언트에 남기며 끝내는 시험이다(Docs/Design/GameNetworking 6.59절의
// "끝").
namespace rocks::net::test::net_prefab_companion_stop_tests_file {

namespace {

constexpr CrewMember Truck{.replicated = true};
// 2번은 1번에 붙어 있다.
constexpr CrewMember Beside[] = {Truck, {}, {.parent = 1}, {}};
constexpr CrewMember Chain[] = {Truck, {.parent = 0}, {.parent = 1}};

// 이쪽에 남았지만 더는 서버를 따르지 않는지다.
bool IsLeft(ClientWorld& client, ObjectHandle mine) noexcept {
    return client.IsLive(mine) && client.receiver->Find(mine).IsNull();
}

} // namespace

// 붙인 프레임에 끝내도 붙은 채 남는다. 트럭을 받지 않는 연결에서는 붙은 것도 없어진다.
TEST(NetPrefabCompanion_AttachedAndStoppedInOneFrame) {
    for (const bool grouped : {false, true}) {
        GameLogCounter logs(NetAllocator());
        CrewLink link;
        link.Open(Beside);
        LateCrewClient outside(link);
        World& world = link.Server();
        auto group = link.server.Server().AddGroup("Crew");
        REQUIRE(group);
        REQUIRE(link.server.Server().SetGroupMember(group.Value(), link.connection, true));
        if (grouped) {
            REQUIRE(link.server.replication->SetActorGroup(link.There(0), group.Value()));
        }

        link.Settle();
        outside.Receive();
        CHECK((outside.Has(0) == !grouped && outside.Has(1) && outside.Has(2) && outside.Has(3)));
        ObjectHandle mine[MaxCrew];
        ObjectHandle others[MaxCrew];
        for (usize index = 0; index < link.size; ++index) {
            mine[index] = link.Here(index);
            others[index] = outside.Here(index);
        }

        AttachActor(world, link.There(1), ArmOf(world, link.There(0)));
        REQUIRE(link.server.Stop(link.There(0), true));
        CHECK((link.IdOf(0).IsNull() && link.IdOf(1).IsNull() && link.IdOf(2).IsNull()));
        CHECK(link.IsCompanion(3));
        link.Settle();
        outside.Receive();
        for (const usize index : {0, 1, 2}) {
            CHECK(IsLeft(link.client, mine[index]));
            CHECK(IsNear(LocationOf(link.Client(), mine[index]),
                         LocationOf(world, link.There(index)), WorldTolerance));
            CHECK((index == 0 || ParentOf(link.Client(), RootOf(link.Client(), mine[index])) ==
                                     ArmOf(link.Client(), mine[index - 1])));
        }

        for (const usize index : {1, 2}) {
            CHECK((grouped ? !outside.other.client.IsLive(others[index])
                           : IsLeft(outside.other.client, others[index])));
        }

        CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
    }
}

// 트럭에 루트가 아닌 component만 붙은 것은 따로 서 있다. 트럭과 함께 끝나지 않는다.
TEST(NetPrefabCompanion_OnlyItsRootFollows) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(Beside);
    World& world = link.Server();
    AttachComponent(world, ArmOf(world, link.There(1)), ArmOf(world, link.There(0)));
    // 그 component에 붙은 딸린 것은 1번을 지나 트럭을 따른다.
    AttachActor(world, link.There(3), ArmOf(world, link.There(1)));
    link.Settle();
    REQUIRE(link.server.Stop(link.There(0), true));
    link.Settle();
    CHECK((link.IsCompanion(1) && link.IsPlaced(1) && link.IdOf(3).IsNull()));
    REQUIRE(world.DestroyActor(link.There(1)));
    const ObjectHandle mine = link.Here(1);
    link.Settle();
    CHECK(!link.client.IsLive(mine));
    CHECK((IsQuiet(logs) && link.error == ErrorCode::None));
}

// 등록된 적이 없는 것을 끝내면 이쪽에 남을 부모가 없다. 붙은 것은 그대로 간다.
TEST(NetPrefabCompanion_StoppingWhatNeverArrived) {
    bool tried = false;
    for (const bool keeps : {false, true}) {
        for (uint64 attempt = 1; attempt < 100 && !tried; ++attempt) {
            CrewLink link;
            link.Open(Beside);
            World& world = link.Server();
            link.server.failing.FailOnAttempt(attempt);
            const ObjectHandle late = link.Add();
            link.server.failing.DisableFailure();
            if (link.server.Has(late)) {
                continue;
            }

            tried = true;
            AttachActor(world, link.There(1), ArmOf(world, late));
            REQUIRE(link.server.Stop(late, keeps));
            link.Settle();
            CHECK((link.IsCompanion(1) && link.IsPlaced(1) && link.IsPlaced(2)));
            CHECK((link.Remote(late).IsNull() && link.error == ErrorCode::None));
        }

        CHECK(tried);
        tried = false;
    }
}

// 아직 쓰지 않은 순간이동이 마지막 자리와 함께 간다.
TEST(NetPrefabCompanion_StoppingKeepsATeleport) {
    for (const bool teleports : {false, true}) {
        CrewLink link;
        link.Open(Chain);
        const ObjectHandle mine = link.Here(0);
        REQUIRE(link.Client().TrackActorTransform(mine, ActorTransformTracking::Own));
        Array<MovedActor> moved(link.client.allocator);
        MoveActor(link.Server(), link.There(0), Vec3d(1.0, 0.0, 0.0));
        link.Settle();
        REQUIRE(link.Client().TakeMovedActors(moved));
        MoveActor(link.Server(), link.There(0), Vec3d(2.0, 0.0, 0.0));
        link.Server().MarkActorMoved(link.There(0), teleports);
        REQUIRE(link.server.Stop(link.There(0), true));
        link.Settle();
        REQUIRE(link.Client().TakeMovedActors(moved));
        bool seen = false;
        for (const MovedActor& entry : moved) {
            seen = seen || (entry.actor == mine && entry.teleported);
        }

        CHECK(seen == teleports);
        CHECK(IsNear(LocationOf(link.Client(), mine), Vec3d(2.0, 0.0, 0.0), LocalTolerance));
    }
}

// 놓은 것은 이쪽의 것이다. component를 더하거나 없애도 알릴 일이 아니다.
TEST(NetPrefabCompanion_LeftOnesAreNotTold) {
    GameLogCounter logs(NetAllocator());
    CrewLink link;
    link.Open(Chain);
    const ObjectHandle hat = link.Here(1);
    const ObjectHandle feather = link.Here(2);
    REQUIRE(link.server.Stop(link.There(0), true));
    link.Settle();
    REQUIRE((IsLeft(link.client, hat) && IsLeft(link.client, feather)));
    World& world = link.Client();
    (void)AddMount(world, hat, RootOf(world, hat));
    (void)AddArm(world, feather, RootOf(world, feather));
    StringBuilder<> text(NetAllocator());
    link.client.receiver->WhyNotReplicated(hat, text);
    CHECK(Has(text.View(), "stopped replicating it"));
    REQUIRE(world.DestroyActor(feather));
    link.Settle();
    CHECK((link.client.IsLive(hat) && IsQuiet(logs) && link.error == ErrorCode::None));
}

} // namespace rocks::net::test::net_prefab_companion_stop_tests_file
