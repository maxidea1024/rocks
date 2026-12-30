#include "NetPlacementTestSupport.h"

#include <Base/InitializerList.h>
#include <NetGame/NetTransform.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorPlacement.h>
#include <World/Movement/ProjectileMovementComponent.generated.h>
#include <World/Movement/ProjectileMovementComponent.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 서버가 위치를 정하다가 이쪽에 놓는 것과, 순간이동으로 치는 때의 시험이다(Docs/Design/
// GameNetworking 6.28·6.32·6.33·6.36절).
namespace rocks::net::test::net_transform_release_tests_file {

namespace {

constexpr uint64 Second = 1'000'000'000;

void SetSpeed(World& world, ObjectHandle actor, const Vec3d& velocity) noexcept {
    CHECK(world.With<SceneComponent>(RootOf(world, actor), [&](SceneComponent& scene) noexcept {
        scene.SetComponentVelocity(velocity);
    }));
}

// 이쪽 World의 actor가 옮겨진 것을 꺼낸다. 옮겨지지 않았으면 moved가 거짓이다.
struct SeenMove {
    bool moved = false;
    bool teleported = false;
};

SeenMove TakeMove(PlacementLink& link, ObjectHandle actor) noexcept {
    Array<MovedActor> moved(link.client.allocator);
    CHECK(link.Client().TakeMovedActors(moved));
    for (const MovedActor& entry : moved) {
        if (entry.actor == link.Remote(actor)) {
            return SeenMove{.moved = true, .teleported = entry.teleported};
        }
    }

    return SeenMove{};
}

} // namespace

// 꺼진 Actor는 지금 자리에 한 번 생기고 그 뒤는 이쪽 것이다. 늦게 와도 지금 자리다.
TEST(NetTransform_LocalActorsStartInPlace) {
    PlacementLink link;
    World& server = link.Server();
    World& client = link.Client();
    const ObjectHandle parent = link.Add();
    const ObjectHandle actor = link.Add();
    MoveActor(server, parent, Vec3d(100.0, 0.0, 0.0));
    AttachActor(server, actor, RootOf(server, parent));
    REQUIRE(link.SetFollows(actor, false));
    SetSpeed(server, actor, Vec3d(30.0, 0.0, 0.0));
    link.Settle();
    const ObjectHandle mine = link.Remote(actor);
    REQUIRE(link.client.IsLive(mine));
    CHECK((!client.IsActorMovedByServer(mine) && ParentOf(client, RootOf(client, mine)).IsNull()));
    CHECK(IsNear(LocationOf(client, mine), Vec3d(100.0, 0.0, 0.0), LocalTolerance));
    CHECK(VelocityOf(client, mine) == Vec3d(30.0, 0.0, 0.0));

    // 그 뒤의 이동은 오지 않는다. 처음부터 다시 와도 이쪽이 옮긴 자리를 지킨다.
    MoveActor(client, mine, Vec3d(7.0, 0.0, 0.0));
    MoveActor(server, actor, Vec3d(55.0, 0.0, 0.0));
    link.Settle();
    CHECK(LocationOf(client, mine) == Vec3d(7.0, 0.0, 0.0));
    // 보내지도 않는다.
    MoveActor(server, actor, Vec3d(56.0, 0.0, 0.0));
    HeldPacket packet;
    link.Hold(packet);
    CHECK(packet.writer.Items().IsEmpty());
    (void)link.Resolve(packet, true);
    REQUIRE(link.server.Configure(actor, NetFilterKind::OwnerOnly, true));
    link.Settle();
    REQUIRE(link.server.Configure(actor, NetFilterKind::Always, true));
    link.server.Server().Resend(link.connection, link.server.Find(actor));
    link.Settle();
    CHECK((link.client.IsLive(mine) && LocationOf(client, mine) == Vec3d(7.0, 0.0, 0.0)));
}

// 켜고 끄는 레코드를 잃어도 마지막 모습에 맞는다. 끈 순간의 자리가 그대로 온다.
TEST(NetTransform_TogglingSurvivesLoss) {
    for (uint32 pattern = 0; pattern < 32; ++pattern) {
        PlacementLink link;
        const ObjectHandle actor = link.Add();
        link.Settle();
        const ObjectHandle mine = link.Remote(actor);
        RandomStream random(0x544f4747 + pattern);
        for (uint32 step = 0; step < 5; ++step) {
            const bool follows = step % 2 == 1;
            const Vec3d place(100.0 * (step + 1), 0.0, 0.0);
            MoveActor(link.Server(), actor, place);
            REQUIRE(link.SetFollows(actor, follows));
            // 비트마다 그 번의 레코드를 처음에 잃는다.
            link.loss = &random;
            link.lossPercent = (pattern >> step & 1) != 0 ? 100 : 0;
            REQUIRE(link.Step());
        }

        link.Settle(4);
        CHECK(!link.Client().IsActorMovedByServer(mine));
        CHECK(IsNear(LocationOf(link.Client(), mine), Vec3d(500.0, 0.0, 0.0), LocalTolerance));
        REQUIRE(link.SetFollows(actor, true));
        MoveActor(link.Server(), actor, Vec3d(1.0, 2.0, 3.0));
        link.Settle();
        CHECK(link.Matches(actor));
    }
}

// 이동 component는 서버가 옮기는 동안 서 있고, 놓으면 받은 속도로 이어서 간다.
TEST(NetTransform_ReleasedActorsKeepMoving) {
    for (const bool stops : {false, true}) {
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle actor = link.Add();
        link.Settle();
        const ObjectHandle mine = link.Remote(actor);
        // 두 쪽의 클래스가 같은 이동 component를 가진 것과 같다.
        auto movement = client.AddComponent<ProjectileMovementComponent>(mine);
        REQUIRE(movement);
        REQUIRE(client.With<ProjectileMovementComponent>(
            movement.Value(), [&](ProjectileMovementComponent& value) noexcept {
                return value.SetVelocity(Vec3d(0.0, 500.0, 0.0));
            }));
        for (uint32 step = 0; step < 10; ++step) {
            link.client.Frame();
        }

        CHECK(link.Matches(actor));
        SetSpeed(server, actor, Vec3d(600.0, 0.0, 0.0));
        MoveActor(server, actor, Vec3d(10.0, 0.0, 0.0));
        link.Settle();
        CHECK(IsNear(LocationOf(client, mine), Vec3d(10.0, 0.0, 0.0), LocalTolerance));
        // 놓는 tick에 옮긴 자리도 간다.
        MoveActor(server, actor, Vec3d(20.0, 0.0, 0.0));
        REQUIRE((stops ? link.server.Stop(actor, true) : link.SetFollows(actor, false)));
        // 끝낸 것은 마지막 값이 확인된 다음에 놓인다.
        REQUIRE((link.Exchange() && link.Exchange()));
        CHECK(!client.IsActorMovedByServer(mine));
        CHECK(IsNear(LocationOf(client, mine), Vec3d(20.0, 0.0, 0.0), LocalTolerance));
        CHECK(VelocityOf(client, mine) == Vec3d(600.0, 0.0, 0.0));
        for (uint32 step = 0; step < 6; ++step) {
            link.client.Frame();
        }

        const Vec3d reached = LocationOf(client, mine);
        CHECK((reached.x > 60.0 && reached.x < 90.0));
        CHECK((stops == link.client.receiver->Find(mine).IsNull()));
    }
}

// 붙은 채로 끝내도 붙어 있던 자리에 남는다. 부모와 자식 어느 쪽을 먼저 끝내도 같다.
TEST(NetTransform_StoppedActorsKeepTheirPlace) {
    for (const uint32 kind : {0u, 1u, 2u, 3u}) {
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle parent = link.Add();
        const ObjectHandle child = link.Add();
        MoveActor(server, parent, Vec3d(100.0, 0.0, 0.0));
        link.Settle();
        const ObjectHandle remoteParent = link.Remote(parent);
        const ObjectHandle remoteChild = link.Remote(child);
        // 옮기고 붙이고 끝내는 것이 한 tick이다.
        MoveActor(server, parent, Vec3d(200.0, 0.0, 0.0));
        MoveActor(server, child, Vec3d(5.0, 0.0, 0.0));
        AttachActor(server, child, ArmOf(server, parent), "Grip");
        const Vec3d expected = LocationOf(server, child);
        if (kind == 1) {
            REQUIRE(link.server.Stop(parent, true));
        }

        if (kind != 3) {
            REQUIRE(link.server.Stop(child, true));
        }

        if (kind == 2 || kind == 3) {
            REQUIRE(link.server.Stop(parent, true));
        }

        link.Settle();
        CHECK(IsNear(LocationOf(client, remoteChild), expected, WorldTolerance));
        CHECK(IsNear(LocationOf(client, remoteParent), Vec3d(200.0, 0.0, 0.0), LocalTolerance));
        const bool attached = kind == 0 || kind == 2;
        CHECK(ParentOf(client, RootOf(client, remoteChild)) ==
              (attached ? ArmOf(client, remoteParent) : ObjectHandle{}));
        CHECK(client.IsActorMovedByServer(remoteChild) == (kind == 3));
    }
}

// 붙은 채 끝낸 것의 부모가 끝내 오지 않으면 5초 뒤에 끝낼 때의 자리에 둔다.
TEST(NetTransform_LostParentsLeaveTheFinalPlace) {
    for (const bool known : {false, true}) {
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle child = link.Add();
        MoveActor(server, child, Vec3d(5.0, 0.0, 0.0));
        if (known) {
            link.Settle();
        }

        const ObjectHandle parent = link.Add();
        MoveActor(server, parent, Vec3d(200.0, 0.0, 0.0));
        AttachActor(server, child, RootOf(server, parent));
        link.server.Frame();
        // 부모의 생성만 잃고, 다시 보내기 전에 부모가 없어진다.
        HeldPacket lost;
        link.Hold(lost);
        const NetObjectId id = link.server.Find(child);
        REQUIRE(link.server.Stop(child, true));
        REQUIRE(server.DestroyActor(parent));
        link.server.Frame();
        (void)link.Resolve(lost, false);
        link.Settle();
        const ObjectHandle mine = link.client.Find(id);
        REQUIRE(link.client.IsLive(mine));
        CHECK(IsNear(LocationOf(client, mine), known ? Vec3d(5.0, 0.0, 0.0) : Vec3d(),
                     LocalTolerance));
        CHECK((known || client.GetActorState(mine).Value() == ActorState::Constructed));
        link.client.nowNs += 6 * Second;
        link.Settle();
        CHECK((link.client.IsLive(mine) && link.client.receiver->Find(mine).IsNull()));
        CHECK(client.GetActorState(mine).Value() == ActorState::Playing);
        CHECK(IsNear(LocationOf(client, mine), Vec3d(205.0, 0.0, 0.0), LocalTolerance));
        CHECK((!client.IsActorMovedByServer(mine) &&
               ParentOf(client, RootOf(client, mine)).IsNull()));
    }
}

// 끝내는 tick의 순간이동과 끄기도 마지막 값에 담긴다.
TEST(NetTransform_LastTickIsSent) {
    for (const bool turnsOff : {false, true}) {
        PlacementLink link;
        World& server = link.Server();
        const ObjectHandle actor = link.Add();
        link.Settle();
        const ObjectHandle mine = link.Remote(actor);
        REQUIRE(link.Client().TrackActorTransform(mine, ActorTransformTracking::Own));
        MoveActor(server, actor, Vec3d(30.0, 0.0, 0.0));
        server.MarkActorMoved(actor, true);
        if (turnsOff) {
            REQUIRE(link.SetFollows(actor, false));
        }

        REQUIRE(link.server.Stop(actor, true));
        REQUIRE((link.Exchange() && link.Exchange()));
        Array<MovedActor> moved(link.client.allocator);
        REQUIRE(link.Client().TakeMovedActors(moved));
        CHECK((moved.Size() == 1 && moved[0].actor == mine && moved[0].teleported));
        CHECK((link.client.IsLive(mine) && link.client.receiver->Find(mine).IsNull()));
        CHECK(!link.Client().IsActorMovedByServer(mine));
        CHECK(IsNear(LocationOf(link.Client(), mine), Vec3d(30.0, 0.0, 0.0), LocalTolerance));
    }
}

// 꺼진 발사체에 늦게 들어온 연결도 받은 속도로 이어서 날린다. 범위 밖에서 끈 것은 돌아올 때 끈
// 자리에 놓인다.
TEST(NetTransform_ReleasedWhileAway) {
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle actor = link.Add();
    link.Settle();
    const ObjectHandle mine = link.Remote(actor);
    REQUIRE(link.server.Configure(actor, NetFilterKind::OwnerOnly, true));
    link.Settle();
    MoveActor(server, actor, Vec3d(400.0, 0.0, 0.0));
    SetSpeed(server, actor, Vec3d(600.0, 0.0, 0.0));
    REQUIRE(link.SetFollows(actor, false));
    link.Settle();
    CHECK((link.client.IsLive(mine) && LocationOf(link.Client(), mine) == Vec3d()));

    OtherClient late(link.server);
    REQUIRE(link.server.Configure(actor, NetFilterKind::Always, true));
    REQUIRE(link.Step());
    CHECK((link.Remote(actor) == mine && !link.Client().IsActorMovedByServer(mine)));
    CHECK(IsNear(LocationOf(link.Client(), mine), Vec3d(400.0, 0.0, 0.0), LocalTolerance));

    late.Receive();
    const ObjectHandle other = late.client.Find(link.server.Find(actor));
    REQUIRE(late.client.IsLive(other));
    CHECK(VelocityOf(*late.client.world, other) == Vec3d(600.0, 0.0, 0.0));
    // 시작하는 이동 component는 자기 속도(0)를 루트에 쓴다. 그래서 다시 준다.
    auto movement = late.client.world->AddComponent<ProjectileMovementComponent>(other);
    REQUIRE(movement);
    REQUIRE(late.client.world->With<ProjectileMovementComponent>(
        movement.Value(), [](ProjectileMovementComponent& value) noexcept {
            return value.SetVelocity(Vec3d(600.0, 0.0, 0.0));
        }));
    for (uint32 step = 0; step < 6; ++step) {
        late.client.Frame();
    }

    const Vec3d reached = LocationOf(*late.client.world, other);
    CHECK((reached.x > 440.0 && reached.x < 470.0));
}

// 이어진 이동은 쓸고 가고, 이어지지 않은 이동은 순간이동이다.
TEST(NetTransform_JumpsAreTeleports) {
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle actor = link.Add();
    const ObjectHandle parent = link.Add();
    link.Settle();
    REQUIRE(link.Client().TrackActorTransform(link.Remote(actor), ActorTransformTracking::Own));
    double x = 0.0;
    const auto step = [&](double distance) noexcept {
        x += distance;
        MoveActor(server, actor, Vec3d(x, 0.0, 0.0));
        CHECK(link.Step());
        return TakeMove(link, actor);
    };
    SeenMove seen = step(150.0);
    CHECK((seen.moved && !seen.teleported));
    seen = step(5'000.0);
    CHECK((seen.moved && seen.teleported));

    // 속도를 보내며 빠르게 난다. 200 m/s다. 받은 자리로 어림한 속도가 느려도 받은 속도로 안다.
    (void)step(1.0);
    SetSpeed(server, actor, Vec3d(20'000.0, 0.0, 0.0));
    seen = step(3'000.0);
    CHECK((seen.moved && !seen.teleported));
    for (uint32 move = 0; move < 5; ++move) {
        seen = step(333.0);
        CHECK((seen.moved && !seen.teleported));
    }

    // 속도 0으로 빠르게 옮겨진다. 처음 한 번만 순간이동이다.
    SetSpeed(server, actor, Vec3d());
    (void)step(1.0);
    for (uint32 frame = 0; frame < 30; ++frame) {
        (void)link.Step();
    }

    (void)TakeMove(link, actor);
    seen = step(250.0);
    CHECK((seen.moved && seen.teleported));
    for (uint32 move = 0; move < 5; ++move) {
        seen = step(250.0);
        CHECK((seen.moved && !seen.teleported));
    }

    // 멈췄다 다시 움직여도 앞의 빠르기를 안다. 그보다 훨씬 멀면 순간이동이다.
    for (uint32 frame = 0; frame < 120; ++frame) {
        (void)link.Step();
    }

    // 쉰 시간으로 나누면 느린 이동이 되어 두 번째부터 순간이동으로 보인다.
    for (uint32 move = 0; move < 3; ++move) {
        seen = step(250.0);
        CHECK((seen.moved && !seen.teleported));
    }

    // 서버가 순간이동이라 한 것은 가까워도 순간이동이다.
    server.MarkActorMoved(actor, true);
    seen = step(1.0);
    CHECK((seen.moved && seen.teleported));
    seen = step(1.0);
    CHECK((seen.moved && !seen.teleported));

    // 붙는 것만으로는 순간이동이 아니다.
    MoveActor(server, parent, Vec3d(x, 0.0, 0.0));
    link.Settle();
    (void)TakeMove(link, actor);
    MoveActor(server, actor, Vec3d());
    AttachActor(server, actor, RootOf(server, parent));
    REQUIRE(link.Step());
    seen = TakeMove(link, actor);
    CHECK((seen.moved && !seen.teleported));

    // 순간이동을 담은 레코드를 잃으면 다음에 닿은 이동이 순간이동이다.
    DetachActor(server, actor);
    link.Settle();
    (void)TakeMove(link, actor);
    server.MarkActorMoved(actor, true);
    HeldPacket lost;
    link.Hold(lost);
    CHECK(!lost.writer.Items().IsEmpty());
    seen = step(1.0);
    CHECK((seen.moved && seen.teleported));
    (void)link.Resolve(lost, false);
    link.Settle();
    CHECK(link.Matches(actor));
}

// 붙이기와 옮기기의 어느 할당이 실패해도 다음 단계에 맞는다.
TEST(NetTransform_RecoversFromEveryFailedAllocation) {
    for (const bool ofWorld : {false, true}) {
        uint32 failures = 0;
        bool failed = true;
        for (uint64 attempt = 1; failed; ++attempt) {
            REQUIRE(attempt < 5'000);
            PlacementLink link;
            World& server = link.Server();
            const ObjectHandle parent = link.Add();
            const ObjectHandle child = link.Add();
            MoveActor(server, parent, Vec3d(100.0, 0.0, 0.0));
            link.Settle();
            const ObjectHandle late = link.Add();
            AttachActor(server, late, ArmOf(server, child), "Grip");
            AttachActor(server, child, MountOf(server, parent), "Grip");
            MoveActor(server, parent, Vec3d(150.0, 0.0, 0.0));
            link.server.Frame();
            link.server.Send();
            rocks::test::NFailAllocator& failing =
                ofWorld ? link.client.objects : link.server.failing;
            failing.FailOnAttempt(attempt);
            (void)link.Exchange();
            failed = failing.Attempts() >= attempt;
            failures += failed ? 1 : 0;
            failing.DisableFailure();
            link.Settle(4);
            CHECK((link.Matches(parent) && link.Matches(child) && link.Matches(late)));
            CHECK(link.error == ErrorCode::None);
        }

        CHECK(failures > 5);
    }
}

} // namespace rocks::net::test::net_transform_release_tests_file
