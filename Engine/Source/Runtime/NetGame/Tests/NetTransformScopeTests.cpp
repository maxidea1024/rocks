#include "NetPlacementTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <NetGame/NetTransform.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorPlacement.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacementFixture.generated.h>

// 범위와 소유가 바뀌거나, 부모를 기다리는 동안 켜고 끄는 때의 시험이다(Docs/Design/GameNetworking
// 6.30·6.32·6.36절).
namespace rocks::net::test::net_transform_scope_tests_file {

using world_fixture::PlacedMount;

namespace {

// 이쪽 World의 actor가 순간이동으로 옮겨졌는지다. 옮겨지지 않았으면 거짓이다.
bool TakeTeleport(PlacementLink& link, ObjectHandle actor) noexcept {
    Array<MovedActor> moved(link.client.allocator);
    CHECK(link.Client().TakeMovedActors(moved));
    for (const MovedActor& entry : moved) {
        if (entry.actor == link.Remote(actor)) {
            return entry.teleported;
        }
    }

    return false;
}

ActorState StateOf(PlacementLink& link, ObjectHandle actor) noexcept {
    auto state = link.Client().GetActorState(link.Remote(actor));
    CHECK(state);
    return state ? state.Value() : ActorState::PendingDestroy;
}

} // namespace

// 범위에서 나갔다 온 것과 횟수가 한 바퀴 돈 것도 순간이동이다. 닿은 body를 튕기지 않는다.
TEST(NetTransform_MissedJumpsAreTeleports) {
    for (const bool leaves : {false, true}) {
        PlacementLink link;
        const ObjectHandle actor = link.Add();
        link.Settle();
        const ObjectHandle mine = link.Remote(actor);
        REQUIRE(link.Client().TrackActorTransform(mine, ActorTransformTracking::Own));
        const uint8 before = PlacementOf(link.server, actor).teleports;
        RandomStream random(1);
        link.loss = &random;
        link.lossPercent = leaves ? 0 : 100;
        if (leaves) {
            REQUIRE(link.server.Configure(actor, NetFilterKind::OwnerOnly, true));
            REQUIRE(link.Step());
        }

        for (uint32 jump = 1; jump <= 16; ++jump) {
            MoveActor(link.Server(), actor, Vec3d(1'000.0 * jump, 0.0, 0.0));
            if (!leaves) {
                link.Server().MarkActorMoved(actor, true);
            }

            REQUIRE(link.Step());
            CHECK((link.client.IsLive(mine) && LocationOf(link.Client(), mine) == Vec3d()));
        }

        CHECK(PlacementOf(link.server, actor).teleports == before);
        (void)TakeTeleport(link, actor);
        REQUIRE(link.server.Configure(actor, NetFilterKind::Always, true));
        link.lossPercent = 0;
        REQUIRE(link.Step());
        CHECK(link.Remote(actor) == mine);
        CHECK((link.Matches(actor) && TakeTeleport(link, actor)));
    }
}

// 부모를 볼 수 없게 되어도, 다시 볼 수 있게 되어도 자식은 튀지 않는다. 꺼 둔 것은 그대로다.
TEST(NetTransform_ScopeChangesDoNotMoveChildren) {
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle player = link.server.Spawn(ObjectTypeIdOf<Actor>(), false);
    const ObjectHandle other = link.server.Spawn(ObjectTypeIdOf<Actor>(), false);
    const ObjectHandle parent = link.Add();
    const ObjectHandle child = link.Add();
    const ObjectHandle still = link.Add();
    MoveActor(server, parent, Vec3d(900.0, 0.0, 0.0));
    MoveActor(server, child, Vec3d(10.0, 0.0, 0.0));
    MoveActor(server, still, Vec3d(20.0, 0.0, 0.0));
    AttachActor(server, child, ArmOf(server, parent), "Grip");
    AttachActor(server, still, MountOf(server, parent));
    REQUIRE(link.SetFollows(still, false));
    link.server.Frame();
    link.server.replication->SyncPlayer(link.connection, player, {});
    link.Settle();
    const Vec3d childPlace = LocationOf(server, child);
    const Vec3d stillPlace = LocationOf(server, still);
    const ObjectHandle mine = link.Remote(still);
    const auto check = [&](bool parentSeen) noexcept {
        REQUIRE(link.Step());
        for (uint32 step = 0; step < 3; ++step) {
            CHECK((link.Remote(parent).IsNull() != parentSeen && link.Matches(child)));
            CHECK(
                IsNear(LocationOf(link.Client(), link.Remote(child)), childPlace, WorldTolerance));
            CHECK((link.Remote(still) == mine &&
                   IsNear(LocationOf(link.Client(), mine), stillPlace, WorldTolerance)));
            REQUIRE(link.Step());
        }
    };
    check(true);
    REQUIRE(link.server.Configure(parent, NetFilterKind::OwnerOnly, false));
    check(false);
    REQUIRE(link.server.SetOwner(parent, player));
    check(true);
    REQUIRE((link.server.SetOwner(still, player) && link.server.SetOwner(child, player)));
    check(true);
    REQUIRE(link.server.SetOwner(parent, other));
    check(false);
    REQUIRE((link.server.SetOwner(still, other) && link.server.SetOwner(child, {})));
    check(false);
    REQUIRE(link.server.Configure(parent, NetFilterKind::Always, false));
    check(true);
}

// 부모를 기다리는 동안 끄면 그 자리에 나타나 이쪽 것이 되고, 켜면 제자리에 멈춘다.
TEST(NetTransform_WaitingActorsMayBeToggled) {
    for (const bool known : {false, true}) {
        PlacementLink link;
        World& server = link.Server();
        ObjectHandle child = known ? link.Add() : ObjectHandle{};
        if (known) {
            REQUIRE(link.SetFollows(child, false));
            link.Settle();
            CHECK(!link.Client().IsActorMovedByServer(link.Remote(child)));
        }

        const ObjectHandle parent = link.Add();
        MoveActor(server, parent, Vec3d(300.0, 0.0, 0.0));
        link.server.Frame();
        HeldPacket held;
        link.Hold(held);
        child = known ? child : link.Add();
        MoveActor(server, child, Vec3d(10.0, 0.0, 0.0));
        AttachActor(server, child, RootOf(server, parent));
        if (known) {
            REQUIRE(link.SetFollows(child, true));
        }

        REQUIRE((link.Step() && link.Step()));
        const ObjectHandle mine = link.Remote(child);
        REQUIRE((link.Remote(parent).IsNull() && link.client.IsLive(mine)));
        CHECK(StateOf(link, child) == (known ? ActorState::Playing : ActorState::Constructed));
        CHECK((!known || (link.Client().IsActorMovedByServer(mine) &&
                          LocationOf(link.Client(), mine) == Vec3d())));
        if (!known) {
            REQUIRE(link.SetFollows(child, false));
            REQUIRE((link.Step() && link.Step()));
            CHECK((StateOf(link, child) == ActorState::Playing &&
                   !link.Client().IsActorMovedByServer(mine)));
            CHECK(IsNear(LocationOf(link.Client(), mine), Vec3d(310.0, 0.0, 0.0), LocalTolerance));
        }

        (void)link.Resolve(held, true);
        link.Settle();
        CHECK(link.Matches(parent));
        CHECK(known ? link.Matches(child)
                    : ParentOf(link.Client(), RootOf(link.Client(), mine)).IsNull());
    }
}

// 마지막 이동과 끄기를 함께 잃어도, 꺼진 뒤의 레코드 하나로 맞는다.
TEST(NetTransform_LastMoveBeforeReleaseIsKept) {
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle parent = link.Add();
    const ObjectHandle actor = link.Add();
    MoveActor(server, parent, Vec3d(100.0, 0.0, 0.0));
    AttachActor(server, actor, RootOf(server, parent));
    link.Settle();
    MoveActor(server, actor, Vec3d(40.0, 0.0, 0.0));
    link.server.Frame();
    HeldPacket moved;
    link.Hold(moved);
    REQUIRE(link.SetFollows(actor, false));
    link.server.Frame();
    HeldPacket released;
    link.Hold(released);
    (void)link.Resolve(moved, false);
    (void)link.Resolve(released, false);
    link.Settle();
    const ObjectHandle mine = link.Remote(actor);
    CHECK(!link.Client().IsActorMovedByServer(mine));
    CHECK(ParentOf(link.Client(), RootOf(link.Client(), mine)).IsNull());
    CHECK(IsNear(LocationOf(link.Client(), mine), Vec3d(140.0, 0.0, 0.0), LocalTolerance));
}

// 서로의 component에 붙은 것도 늦게 들어온 연결에 모두 나타난다.
TEST(NetTransform_MutualAttachmentsAppear) {
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle first = link.Add();
    const ObjectHandle second = link.Add();
    auto left = server.AddComponent<PlacedMount>(first);
    auto right = server.AddComponent<PlacedMount>(second);
    REQUIRE((left && right));
    AttachActor(server, first, right.Value());
    AttachActor(server, second, left.Value());
    MoveActor(server, first, Vec3d(10.0, 0.0, 0.0));
    link.Settle();
    CHECK((link.Matches(first) && link.Matches(second)));
    DetachActor(server, first);
    link.Settle();
    CHECK((link.Matches(first) && link.Matches(second)));
}

// 이쪽 부모의 루트가 나중에 바뀌어도 루트에 붙은 자식은 새 루트로 옮겨 간다.
TEST(NetTransform_ChildrenFollowALateRoot) {
    PlacementLink link;
    const ObjectHandle parent = link.Add(ObjectTypeIdOf<Actor>());
    const ObjectHandle child = link.Add();
    const auto addRoot = [](World& world, ObjectHandle actor) noexcept {
        auto root = world.AddComponent<SceneComponent>(actor);
        CHECK(root);
        CHECK(world.With<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRootComponent(root.Value()); }));
    };
    addRoot(link.Server(), parent);
    link.Settle();
    const ObjectHandle mine = link.Remote(parent);
    addRoot(link.Client(), mine);
    addRoot(link.Server(), parent);
    AttachActor(link.Server(), child, RootOf(link.Server(), parent));
    link.Settle();
    const ObjectHandle old = RootOf(link.Client(), mine);
    CHECK(ParentOf(link.Client(), RootOf(link.Client(), link.Remote(child))) == old);
    addRoot(link.Client(), mine);
    link.Settle();
    CHECK((RootOf(link.Client(), mine) != old && link.Matches(child)));
}

// 실행 중에 더한 component에 붙은 자식은 그 component가 온 뒤에 붙는다.
TEST(NetTransform_ChildrenWaitForNewParts) {
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle parent = link.Add();
    const ObjectHandle child = link.Add();
    link.Settle();
    auto added = server.AddComponent<PlacedMount>(parent);
    REQUIRE(added);
    link.server.Frame();
    HeldPacket held;
    link.Hold(held);
    AttachActor(server, child, added.Value());
    MoveActor(server, child, Vec3d(3.0, 0.0, 0.0));
    REQUIRE(link.Step());
    CHECK(ParentOf(link.Client(), RootOf(link.Client(), link.Remote(child))).IsNull());
    (void)link.Resolve(held, false);
    link.Settle();
    CHECK((link.Matches(child) && !link.RemoteOf(added.Value()).IsNull()));

    // 그 component를 서버가 없애면 자식은 부모의 루트로 옮겨 간다.
    const Vec3d place = LocationOf(server, child);
    REQUIRE(server.DestroyComponent(added.Value()));
    link.Settle();
    CHECK((link.Matches(child) && IsNear(LocationOf(server, child), place, LocalTolerance)));
}

// 부분이 많아 큰 메시지로 오는 자식도 제자리에서 시작한다. 부모가 먼저 오든 나중에 오든 같다.
TEST(NetTransform_LargeChildrenStartInPlace) {
    for (const bool parentFirst : {false, true}) {
        PlacementLink link;
        World& server = link.Server();
        const ObjectHandle parent = link.Add();
        const ObjectHandle child = link.Add();
        for (uint32 index = 0; index < 200; ++index) {
            REQUIRE(server.AddComponent<PlacedMount>(child));
        }

        MoveActor(server, parent, Vec3d(300.0, 0.0, 0.0));
        MoveActor(server, child, Vec3d(10.0, 0.0, 0.0));
        AttachActor(server, child, ArmOf(server, parent), "Grip");
        link.server.Frame();
        HeldPacket held;
        link.Hold(held);
        if (parentFirst) {
            (void)link.Resolve(held, true);
            link.client.receiver->Settle(nullptr, link.client.nowNs);
            // 패킷에 들지 못했다.
            CHECK((link.Matches(parent) && link.Remote(child).IsNull()));
        }

        REQUIRE((link.Exchange() && link.Exchange()));
        CHECK(!link.Remote(child).IsNull());
        CHECK((parentFirst || StateOf(link, child) == ActorState::Constructed));
        if (!parentFirst) {
            (void)link.Resolve(held, true);
        }

        link.Settle();
        CHECK((link.Matches(parent) && link.Matches(child)));
        CHECK(StateOf(link, child) == ActorState::Playing);
    }
}

// 받는 쪽을 닫으면 아무것도 옮기지 않는다. 남은 것은 게임의 것이다.
TEST(NetTransform_ClosingMovesNothing) {
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle parent = link.Add();
    const ObjectHandle child = link.Add();
    MoveActor(server, parent, Vec3d(100.0, 0.0, 0.0));
    AttachActor(server, child, RootOf(server, parent));
    link.Settle();
    const ObjectHandle mine = link.Remote(child);
    const ObjectHandle remoteParent = link.Remote(parent);
    const Vec3d place = LocationOf(link.Client(), mine);
    link.client.receiver.Reset();
    REQUIRE((link.client.IsLive(mine) && link.client.IsLive(remoteParent)));
    CHECK(LocationOf(link.Client(), mine) == place);
    CHECK(ParentOf(link.Client(), RootOf(link.Client(), mine)) ==
          RootOf(link.Client(), remoteParent));
}

} // namespace rocks::net::test::net_transform_scope_tests_file
