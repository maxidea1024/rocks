#include "NetPlacementTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <NetGame/NetTransform.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/ActorPlacement.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 범위와 소유가 바뀌거나, 부모를 기다리는 동안 켜고 끄는 때의 시험이다(Docs/Design/GameNetworking
// 6.30·6.32·6.36절).
namespace rocks::net::test::net_transform_scope_tests_file {

using world_fixture::PlacedActor;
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

void SetCharge(World& world, ObjectHandle mount, int32 charge) noexcept {
    REQUIRE(world.With<PlacedMount>(
        mount, [charge](PlacedMount& value) noexcept { value.charge = charge; }));
    auto type = world.Objects().AcquireType(world.Access(), mount);
    REQUIRE(type);
    for (const FieldSchema& field : type.Value().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView("charge")) {
            CHECK(world.Objects().MarkNetDirty(world.Access(), mount, field.id));
        }
    }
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

        (void)link.Resolve(held, false);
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

// 부모를 받지 않는 연결도 자식을 제자리에서 본다. 부모를 받는 연결도 같은 값을 받는다.
TEST(NetTransform_EveryConnectionSeesTheChild) {
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle player = link.server.Spawn(ObjectTypeIdOf<Actor>(), false);
    const ObjectHandle parent = link.Add();
    const ObjectHandle child = link.Add();
    link.server.Frame();
    link.server.replication->SyncPlayer(link.connection, player, {});
    REQUIRE(link.server.SetOwner(parent, player));
    REQUIRE(link.server.Configure(parent, NetFilterKind::OwnerOnly, false));
    AttachActor(server, child, ArmOf(server, parent), "Grip");
    OtherClient other(link.server);
    for (const double x : {100.0, 250.0}) {
        MoveActor(server, parent, Vec3d(x, 0.0, 0.0));
        REQUIRE(link.Step());
        other.Receive();
        CHECK((link.Matches(parent) && link.Matches(child)));
        CHECK(other.client.Find(link.server.Find(parent)).IsNull());
        const ObjectHandle seen = other.client.Find(link.server.Find(child));
        REQUIRE(other.client.IsLive(seen));
        CHECK(IsNear(LocationOf(*other.client.world, seen), LocationOf(server, child),
                     WorldTolerance));
    }
}

// 부모가 아직 갈 곳을 기다려도, 거기에 바르게 붙은 자식은 떨어지지 않고 상대 값만 따라간다.
TEST(NetTransform_ChildrenStayOnWaitingParents) {
    PlacementLink link;
    World& server = link.Server();
    World& client = link.Client();
    const ObjectHandle middle = link.Add();
    const ObjectHandle child = link.Add();
    AttachActor(server, child, RootOf(server, middle));
    link.Settle();
    const ObjectHandle mine = link.Remote(child);
    const ObjectHandle top = link.Add();
    MoveActor(server, top, Vec3d(700.0, 0.0, 0.0));
    link.server.Frame();
    HeldPacket lost;
    link.Hold(lost);
    AttachActor(server, middle, RootOf(server, top));
    MoveActor(server, child, Vec3d(0.0, 9.0, 0.0));
    REQUIRE((link.Step() && link.Step()));
    CHECK(ParentOf(client, RootOf(client, mine)) == RootOf(client, link.Remote(middle)));
    CHECK(IsNear(LocationOf(client, mine), Vec3d(0.0, 9.0, 0.0), LocalTolerance));
    (void)link.Resolve(lost, false);
    link.Settle();
    CHECK((link.Matches(top) && link.Matches(middle) && link.Matches(child)));

    // 없어지는 중인 부모에 붙어 있던 것도 그 frame에는 그대로다.
    REQUIRE(client.DestroyActor(link.Remote(middle)));
    MoveActor(server, child, Vec3d(0.0, 11.0, 0.0));
    REQUIRE(link.Exchange());
    CHECK(!ParentOf(client, RootOf(client, mine)).IsNull());
}

// 같은 component의 다른 socket으로 가라는 값이다. 부모가 갈 곳을 기다리면 지금 보이는 부모의 새
// socket에 붙고, 부모가 없어지는 중이면 옛 socket을 따라가지 않고 서 있는다.
TEST(NetTransform_NewSocketsWaitInPlace) {
    PlacementLink link;
    World& server = link.Server();
    World& client = link.Client();
    const ObjectHandle middle = link.Add();
    const ObjectHandle child = link.Add();
    AttachActor(server, child, ArmOf(server, middle));
    link.Settle();
    const ObjectHandle mine = link.Remote(child);
    const Vec3d before = LocationOf(client, mine);
    const ObjectHandle top = link.Add();
    MoveActor(server, top, Vec3d(700.0, 0.0, 0.0));
    link.server.Frame();
    HeldPacket lost;
    link.Hold(lost);
    AttachActor(server, middle, RootOf(server, top));
    AttachActor(server, child, ArmOf(server, middle), "Grip");
    REQUIRE((link.Step() && link.Step()));
    const ObjectHandle remoteMiddle = link.Remote(middle);
    CHECK(ParentOf(client, RootOf(client, remoteMiddle)).IsNull());
    CHECK(ParentOf(client, RootOf(client, mine)) == ArmOf(client, remoteMiddle));
    CHECK(IsNear(LocationOf(client, mine), before + Vec3d(0.0, 0.0, 50.0), LocalTolerance));
    (void)link.Resolve(lost, false);
    link.Settle();
    CHECK((link.Matches(top) && link.Matches(middle) && link.Matches(child)));

    const Vec3d last = LocationOf(client, mine);
    REQUIRE(client.DestroyActor(remoteMiddle));
    AttachActor(server, child, ArmOf(server, middle));
    REQUIRE(link.Exchange());
    CHECK(ParentOf(client, RootOf(client, mine)).IsNull());
    CHECK(IsNear(LocationOf(client, mine), last, LocalTolerance));
}

// 셋이 서로의 위아래를 돌려도, 어느 레코드를 잃어도 풀린다.
TEST(NetTransform_RotatedChainsSettle) {
    for (uint32 lost = 0; lost < 8; ++lost) {
        PlacementLink link;
        World& server = link.Server();
        ObjectHandle actors[3];
        for (ObjectHandle& actor : actors) {
            actor = link.Add();
            MoveActor(server, actor, Vec3d(10.0, 0.0, 0.0));
        }

        AttachActor(server, actors[1], RootOf(server, actors[0]));
        AttachActor(server, actors[2], RootOf(server, actors[1]));
        link.Settle();
        // 0 ← 1 ← 2가 2 ← 0 ← 1이 된다. 한 걸음마다 다른 패킷이다.
        RandomStream random(1);
        link.loss = &random;
        for (uint32 step = 0; step < 3; ++step) {
            if (step == 0) {
                DetachActor(server, actors[2]);
            } else if (step == 1) {
                AttachActor(server, actors[0], RootOf(server, actors[2]));
            } else {
                MoveActor(server, actors[1], Vec3d(20.0, 0.0, 0.0));
            }

            link.lossPercent = (lost >> step & 1) != 0 ? 100 : 0;
            REQUIRE(link.Step());
        }

        link.Settle();
        for (const ObjectHandle actor : actors) {
            CHECK(link.Matches(actor));
        }
    }
}

// 부모의 루트가 비어도 부모는 제자리에 남고, 자식은 붙은 component를 그대로 따라간다.
TEST(NetTransform_ParentsMayLoseTheirRoot) {
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle parent = link.Add();
    const ObjectHandle child = link.Add();
    MoveActor(server, parent, Vec3d(100.0, 0.0, 0.0));
    AttachActor(server, child, RootOf(server, parent));
    link.Settle();
    const ObjectHandle mine = link.Remote(parent);
    REQUIRE(server.With<Actor>(parent,
                               [](Actor& value) noexcept { return value.SetRootComponent({}); }));
    link.Settle();
    CHECK(PlacementOf(link.server, parent).mode == NetPlacementMode::None);
    CHECK(LocationOf(link.Client(), mine) == Vec3d(100.0, 0.0, 0.0));
    CHECK(link.Matches(child));
}

// 움직일 수 없는 루트와, 크기가 고르지 않은 부모 아래에서 돌아간 자식도 처음부터 제자리다.
TEST(NetTransform_UnusualRootsStartInPlace) {
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle fixed = link.Add();
    MoveActor(server, fixed, Vec3d(50.0, 0.0, 0.0));
    REQUIRE(server.With<SceneComponent>(RootOf(server, fixed), [](SceneComponent& scene) noexcept {
        scene.SetMobility(ComponentMobility::Static);
    }));
    const ObjectHandle hidden = link.server.Spawn(ObjectTypeIdOf<PlacedActor>(), false);
    const ObjectHandle seen = link.Add();
    const ObjectHandle sheared[] = {link.Add(), link.Add()};
    for (uint32 index = 0; index < 2; ++index) {
        const ObjectHandle parent = index == 0 ? hidden : seen;
        REQUIRE(
            server.With<SceneComponent>(RootOf(server, parent), [](SceneComponent& scene) noexcept {
                return scene.SetRelativeScale(Vec3d(3.0, 1.0, 1.0));
            }));
        MoveActor(server, sheared[index], Vec3d(10.0, 20.0, 0.0));
        REQUIRE(server.With<SceneComponent>(
            RootOf(server, sheared[index]), [](SceneComponent& scene) noexcept {
                return scene.SetRelativeRotation(Rotator<double>(0.0, 45.0, 0.0).ToQuaternion());
            }));
        AttachActor(server, sheared[index], RootOf(server, parent));
    }

    REQUIRE(link.Step());
    CHECK((link.Matches(fixed) && link.Matches(sheared[0]) && link.Matches(sheared[1])));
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
    REQUIRE(server.With<SceneComponent>(added.Value(), [&](SceneComponent& scene) noexcept {
        return scene.AttachTo(RootOf(server, parent), AttachmentRules::KeepRelativeTransform());
    }));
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
    CHECK(ParentOf(link.Client(), RootOf(link.Client(), link.Remote(child))) ==
          RootOf(link.Client(), link.Remote(parent)));
}

// 부분이 많아 큰 메시지로 오는 자식도 제자리에서 시작한다. 부모가 먼저 오든 나중에 오든 같다.
TEST(NetTransform_LargeChildrenStartInPlace) {
    for (const bool parentFirst : {false, true}) {
        PlacementLink link;
        World& server = link.Server();
        const ObjectHandle parent = link.Add();
        const ObjectHandle child = link.Add();
        for (uint32 index = 0; index < 200; ++index) {
            auto mount = server.AddComponent<PlacedMount>(child);
            REQUIRE(mount);
            // 0이면 작아서 한 패킷에 다 든다.
            SetCharge(server, mount.Value(), 0x40000000 + static_cast<int32>(index));
        }

        MoveActor(server, parent, Vec3d(300.0, 0.0, 0.0));
        MoveActor(server, child, Vec3d(10.0, 0.0, 0.0));
        AttachActor(server, child, ArmOf(server, parent), "Grip");
        link.server.Frame();
        HeldPacket held;
        CHECK(link.HoldSome(held));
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
            (void)link.Resolve(held, false);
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
    // 놓은 것이 아니다. 곧 World도 닫힌다.
    CHECK(link.Client().IsActorMovedByServer(mine));
    CHECK(ParentOf(link.Client(), RootOf(link.Client(), mine)) ==
          RootOf(link.Client(), remoteParent));
}

} // namespace rocks::net::test::net_transform_scope_tests_file
