#include "NetPlacementTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <NetGame/NetTransform.generated.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// component와 Actor가 서로에 붙어 있을 때 시작하고 옮기는 차례, 기다림과 놓기, 메모리 실패의
// 시험이다(Docs/Design/GameNetworking 6.35·6.36절).
namespace rocks::net::test::net_component_order_tests_file {

using world_fixture::PlacedActor;
using world_fixture::PlacedMount;

namespace {

constexpr uint64 Second = 1'000'000'000;

// 이쪽 World에서 PlacedMount가 등록되고 PlacedActor가 깨어난 자리를 적는다. 범위를 벗어나면 푼다.
struct StartWatch {
    struct Start {
        ObjectHandle object;
        ObjectHandle parent;
        Vec3d location;
    };

    explicit StartWatch(PlacementLink& link) noexcept
        : world(link.client.world.Get()), starts(link.server.allocator) {
        PlacedMount::SetRegisterHook(
            [](PlacedMount& mount, void* user) noexcept {
                static_cast<StartWatch*>(user)->Note(mount.GetWorld(), mount.Handle(),
                                                     mount.Parent(),
                                                     mount.WorldTransformOrComponents());
            },
            this);
        PlacedMount::SetAwakeHook(
            [](PlacedMount& mount, void* user) noexcept {
                const auto& watch = *static_cast<StartWatch*>(user);
                return watch.awakeMoves && &mount.GetWorld() == watch.world
                           ? mount.SetRelativeLocation(Vec3d(9.0, 9.0, 9.0))
                           : Result<void>::Success();
            },
            this);
        PlacedActor::SetHook(
            [](PlacedActor& actor, PlacedActor::Moment moment, void* user) noexcept {
                if (moment == PlacedActor::Moment::Awake) {
                    Transform place;
                    place.translation = actor.ActorLocation();
                    static_cast<StartWatch*>(user)->Note(actor.GetWorld(), actor.Handle(), {},
                                                         place);
                }

                return Result<void>::Success();
            },
            this);
    }

    ~StartWatch() {
        PlacedMount::SetRegisterHook(nullptr, nullptr);
        PlacedMount::SetAwakeHook(nullptr, nullptr);
        PlacedActor::SetHook(nullptr, nullptr);
    }

    StartWatch(const StartWatch&) = delete;
    StartWatch& operator=(const StartWatch&) = delete;

    void Note(World& from, ObjectHandle object, ObjectHandle parent,
              const Transform& place) noexcept {
        if (&from == world) {
            CHECK(starts.TryPushBack(
                Start{.object = object, .parent = parent, .location = place.translation}));
        }
    }

    // 이 자리에서 한 번만 시작했는지다.
    bool StartedAt(ObjectHandle object, const Vec3d& location) const noexcept {
        uint32 count = 0;
        bool near = false;
        for (const Start& start : starts) {
            if (start.object == object) {
                ++count;
                near = IsNear(start.location, location, WorldTolerance);
            }
        }

        return count == 1 && near;
    }

    bool HasStarted(ObjectHandle object) const noexcept {
        for (const Start& start : starts) {
            if (start.object == object) {
                return true;
            }
        }

        return false;
    }

    World* world;
    Array<Start> starts;
    // OnAwake에서 받은 자리를 덮는다.
    bool awakeMoves = false;
};

bool IsWaiting(PlacementLink& link, ObjectHandle component) noexcept {
    auto state = link.Client().GetComponentState(link.RemoteOf(component));
    return state && state.Value() == ComponentState::Constructed;
}

bool IsActorWaiting(PlacementLink& link, ObjectHandle actor) noexcept {
    auto state = link.Client().GetActorState(link.Remote(actor));
    return state && state.Value() == ActorState::Constructed;
}

} // namespace

// 더한 component는 받은 자리에서 등록된다. 클래스의 기본 자리에 한 번도 나타나지 않는다. OnAwake가
// 옮겨도 끝낸 뒤에는 받은 자리다.
TEST(NetComponentOrder_PartsStartWhereTheServerHasThem) {
    for (const bool known : {false, true}) {
        for (const bool awakeMoves : {false, true}) {
            PlacementLink link;
            StartWatch watch(link);
            watch.awakeMoves = awakeMoves;
            World& server = link.Server();
            const ObjectHandle other = link.Add();
            const ObjectHandle actor = link.Add();
            MoveActor(server, other, Vec3d(0.0, 0.0, 400.0));
            MoveActor(server, actor, Vec3d(300.0, 0.0, 0.0));
            if (known) {
                link.Settle();
            }

            const ObjectHandle parts[] = {
                AddMount(server, actor, ArmOf(server, actor), Vec3d(1.0, 2.0, 3.0)),
                AddMount(server, actor, RootOf(server, other), Vec3d(4.0, 5.0, 6.0)),
                AddMount(server, actor, {}, Vec3d(-70.0, 0.0, 0.0))};
            if (!known) {
                MoveComponent(server, MountOf(server, actor), Vec3d(0.0, 0.0, 77.0));
            }

            REQUIRE(link.Step());
            for (const ObjectHandle part : parts) {
                CHECK(watch.StartedAt(link.RemoteOf(part), ComponentLocationOf(server, part)));
                CHECK(link.MatchesPart(part));
            }

            // 선언된 것도 새 Actor와 함께 받은 자리에서 시작한다.
            CHECK(watch.StartedAt(link.RemoteOf(MountOf(server, actor)),
                                  ComponentLocationOf(server, MountOf(server, actor))));
            link.Settle();
            CHECK((link.MatchesPart(MountOf(server, actor)) && link.Matches(actor)));
        }
    }
}

// 붙을 Actor가 아직 없으면 더한 component는 시작하지 않고, 그 아래의 것도 함께 기다린다. 선언된
// 것은 Actor와 함께 시작해 지금 자리에 서 있다. Actor는 늦지 않는다.
TEST(NetComponentOrder_NewPartsWaitForTheirParent) {
    PlacementLink link;
    StartWatch watch(link);
    World& server = link.Server();
    World& client = link.Client();
    const ObjectHandle late = link.Add();
    MoveActor(server, late, Vec3d(300.0, 0.0, 0.0));
    link.server.Frame();
    HeldPacket lost;
    link.Hold(lost);
    const ObjectHandle actor = link.Add();
    const ObjectHandle lower = AddMount(server, actor, {}, Vec3d(0.0, 0.0, 5.0));
    const ObjectHandle upper = AddMount(server, actor, ArmOf(server, late), Vec3d(1.0, 0.0, 0.0));
    AttachComponent(server, lower, upper, "Grip");
    const ObjectHandle arm = ArmOf(server, actor);
    FlagComponent(server, arm);
    AttachComponent(server, arm, RootOf(server, late));
    REQUIRE((link.Step() && link.Step()));
    CHECK((link.Matches(actor) && link.MatchesPart(MountOf(server, actor))));
    CHECK((IsWaiting(link, upper) && IsWaiting(link, lower)));
    CHECK((!watch.HasStarted(link.RemoteOf(upper)) && !watch.HasStarted(link.RemoteOf(lower))));
    CHECK(ParentOf(client, link.RemoteOf(arm)).IsNull());
    CHECK(IsNear(ComponentLocationOf(client, link.RemoteOf(arm)), Vec3d(100.0, 0.0, 0.0),
                 WorldTolerance));

    (void)link.Resolve(lost, false);
    REQUIRE(link.Exchange());
    for (const ObjectHandle part : {upper, lower}) {
        CHECK(watch.StartedAt(link.RemoteOf(part), ComponentLocationOf(server, part)));
        CHECK(link.MatchesPart(part));
    }

    CHECK((link.MatchesPart(arm) && link.Matches(late)));
}

// 포탑이 돈 것과 거기에 붙은 새 Actor가 한 묶음에 오면, 새 Actor는 돈 뒤의 자리에서 시작한다.
TEST(NetComponentOrder_RidersStartOnTheMovedPart) {
    for (const bool declared : {true, false}) {
        PlacementLink link;
        StartWatch watch(link);
        World& server = link.Server();
        const ObjectHandle actor = link.Add();
        const ObjectHandle turret =
            declared ? ArmOf(server, actor) : AddMount(server, actor, RootOf(server, actor));
        FlagComponent(server, turret);
        link.Settle();
        CHECK(server.With<SceneComponent>(turret, [](SceneComponent& scene) noexcept {
            return scene.SetRelativeRotation(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion());
        }));
        MoveComponent(server, turret, Vec3d(0.0, 0.0, 200.0));
        const ObjectHandle rider = link.Add();
        MoveActor(server, rider, Vec3d(100.0, 0.0, 0.0));
        AttachActor(server, rider, turret, "Grip");
        REQUIRE(link.Step());
        CHECK((link.MatchesPart(turret) && link.Matches(rider)));
        CHECK(watch.StartedAt(link.Remote(rider), LocationOf(server, rider)));
    }
}

// 새 Actor가 오고, 있던 component가 거기로 옮겨 가고, 그 component에 또 새 Actor가 붙는다. 한
// 묶음에 모두 제자리에서 시작한다.
TEST(NetComponentOrder_PartsMoveToNewActorsFirst) {
    for (const bool riderFirst : {false, true}) {
        PlacementLink link;
        StartWatch watch(link);
        World& server = link.Server();
        const ObjectHandle actor = link.Add();
        const ObjectHandle turret = AddMount(server, actor, RootOf(server, actor));
        link.Settle();
        const ObjectHandle one = link.Add();
        const ObjectHandle two = link.Add();
        const ObjectHandle host = riderFirst ? two : one;
        const ObjectHandle rider = riderFirst ? one : two;
        MoveActor(server, host, Vec3d(0.0, 800.0, 0.0));
        AttachComponent(server, turret, ArmOf(server, host), "Grip");
        MoveActor(server, rider, Vec3d(5.0, 0.0, 0.0));
        AttachActor(server, rider, turret);
        REQUIRE(link.Step());
        CHECK((link.Matches(host) && link.MatchesPart(turret) && link.Matches(rider)));
        CHECK(watch.StartedAt(link.Remote(host), LocationOf(server, host)));
        CHECK(watch.StartedAt(link.Remote(rider), LocationOf(server, rider)));
    }
}

// A의 component가 B에, B의 루트가 A에 붙은 것은 고리가 아니다. 어느 쪽이 먼저 와도 풀린다.
TEST(NetComponentOrder_CrossedAttachmentsSettle) {
    for (const uint32 firstLost : {0u, 1u, 2u}) {
        for (const bool ownerFirst : {false, true}) {
            PlacementLink link;
            StartWatch watch(link);
            World& server = link.Server();
            const ObjectHandle one = link.Add();
            HeldPacket lost;
            if (firstLost != 0) {
                link.server.Frame();
                link.Hold(lost);
            }

            const ObjectHandle two = link.Add();
            const ObjectHandle owner = ownerFirst ? one : two;
            const ObjectHandle rider = ownerFirst ? two : one;
            MoveActor(server, owner, Vec3d(0.0, 0.0, 100.0));
            AttachActor(server, rider, RootOf(server, owner));
            const ObjectHandle part =
                AddMount(server, owner, ArmOf(server, rider), Vec3d(3.0, 0.0, 0.0));
            if (firstLost == 2) {
                REQUIRE((link.Step() && link.Step()));
                CHECK(!watch.HasStarted(link.RemoteOf(part)));
            }

            if (firstLost != 0) {
                (void)link.Resolve(lost, false);
            }

            REQUIRE(link.Step());
            CHECK((link.Matches(owner) && link.Matches(rider) && link.MatchesPart(part)));
            CHECK(watch.StartedAt(link.RemoteOf(part), ComponentLocationOf(server, part)));
        }
    }
}

// 붙은 것에는 고리가 없지만 새 Actor가 자기 component를 거쳐 자기를 기다린다: A의 루트가 B의
// component에, 그것이 A의 component에, 그것이 멀리 있는 C에 붙었다. 하나가 먼저 시작해 같은
// 묶음에서 풀린다. C가 아직 오지 않았으면 고리가 아니라 C를 기다리는 것이라 아무것도 먼저 시작하지
// 않는다.
TEST(NetComponentOrder_NewActorsWaitingForThemselvesStart) {
    for (const bool farLost : {false, true}) {
        for (const bool ownerFirst : {false, true}) {
            PlacementLink link;
            StartWatch watch(link);
            World& server = link.Server();
            const ObjectHandle far = link.Add();
            MoveActor(server, far, Vec3d(0.0, 0.0, 1'000.0));
            HeldPacket lost;
            if (farLost) {
                link.server.Frame();
                link.Hold(lost);
            } else {
                link.Settle();
            }

            const ObjectHandle one = link.Add();
            const ObjectHandle two = link.Add();
            const ObjectHandle self = ownerFirst ? one : two;
            const ObjectHandle other = ownerFirst ? two : one;
            const ObjectHandle outer =
                AddMount(server, self, ArmOf(server, far), Vec3d(1.0, 0.0, 0.0));
            const ObjectHandle inner = AddMount(server, other, outer, Vec3d(0.0, 2.0, 0.0));
            AttachActor(server, self, inner, "Grip");
            MoveActor(server, self, Vec3d(0.0, 0.0, 3.0));
            if (farLost) {
                REQUIRE((link.Step() && link.Step()));
                CHECK((IsActorWaiting(link, self) && link.Matches(other)));
                CHECK((IsWaiting(link, outer) && IsWaiting(link, inner)));
                CHECK(!watch.HasStarted(link.Remote(self)));
                (void)link.Resolve(lost, false);
            }

            REQUIRE(link.Step());
            CHECK((link.Matches(far) && link.Matches(self) && link.Matches(other)));
            CHECK((link.MatchesPart(outer) && link.MatchesPart(inner)));
            // 먼저 시작한 Actor만 자리를 모른 채 시작했다.
            for (const ObjectHandle part : {outer, inner}) {
                CHECK(watch.StartedAt(link.RemoteOf(part), ComponentLocationOf(server, part)));
            }
        }
    }
}

// 선언 component를 거쳐서도 자기를 기다린다. 그것은 부분이 아니므로 자리를 담은 부분으로 따라간다.
TEST(NetComponentOrder_NewActorsMayWaitForTheirDeclaredParts) {
    PlacementLink link;
    World& server = link.Server();
    const ObjectHandle far = link.Add();
    MoveActor(server, far, Vec3d(0.0, 0.0, 1'000.0));
    link.Settle();
    const ObjectHandle self = link.Add();
    const ObjectHandle other = link.Add();
    const ObjectHandle arm = ArmOf(server, self);
    FlagComponent(server, arm);
    AttachComponent(server, arm, ArmOf(server, far), "Grip");
    MoveComponent(server, arm, Vec3d(1.0, 0.0, 0.0));
    const ObjectHandle inner = AddMount(server, other, arm, Vec3d(0.0, 2.0, 0.0));
    AttachActor(server, self, inner, "Grip");
    MoveActor(server, self, Vec3d(0.0, 0.0, 3.0));
    REQUIRE(link.Step());
    CHECK((link.Matches(far) && link.Matches(self) && link.Matches(other)));
    CHECK((link.MatchesPart(arm) && link.MatchesPart(inner)));
}

// 두 component의 위아래가 바뀌고 어느 쪽 레코드를 잃어도 풀린다. 한 Actor의 것이든 두 Actor의
// 것이든 같다.
TEST(NetComponentOrder_SwappedPartsSettle) {
    for (const bool sameActor : {true, false}) {
        for (const uint32 lostFirst : {0u, 1u, 2u}) {
            PlacementLink link;
            World& server = link.Server();
            const ObjectHandle first = link.Add();
            const ObjectHandle second = sameActor ? first : link.Add();
            const ObjectHandle upper =
                AddMount(server, first, RootOf(server, first), Vec3d(100.0, 0.0, 0.0));
            const ObjectHandle lower = AddArm(server, second, upper, Vec3d(10.0, 0.0, 0.0));
            link.Settle();
            REQUIRE((link.MatchesPart(upper) && link.MatchesPart(lower)));
            AttachComponent(server, lower, RootOf(server, second));
            HeldPacket held;
            if (lostFirst == 1) {
                link.Hold(held);
            }

            AttachComponent(server, upper, lower, "Grip");
            if (lostFirst == 2) {
                link.Hold(held);
                MoveComponent(server, upper, Vec3d(20.0, 0.0, 0.0));
            }

            REQUIRE(link.Step());
            if (lostFirst != 0) {
                (void)link.Resolve(held, false);
            }

            link.Settle();
            CHECK((link.MatchesPart(upper) && link.MatchesPart(lower)));
            CHECK((link.Matches(first) && link.Matches(second)));
        }
    }
}

// component에 붙어 있던 Actor로 그 component가 옮겨 가고 Actor의 레코드만 잃으면, 이쪽에서는 아직
// 고리다. component는 지금 자리에 서서 기다리고, 그 Actor의 새 값이 오면 붙는다.
TEST(NetComponentOrder_OldRootsHoldThePart) {
    for (const bool deeper : {false, true}) {
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle actor = link.Add();
        const ObjectHandle part = AddMount(server, actor, RootOf(server, actor));
        const ObjectHandle middle = link.Add();
        const ObjectHandle rider = deeper ? link.Add() : middle;
        AttachActor(server, middle, part, "Grip");
        if (deeper) {
            AttachActor(server, rider, ArmOf(server, middle));
        }

        link.Settle();
        DetachActor(server, middle);
        HeldPacket held;
        link.Hold(held);
        AttachComponent(server, part, ArmOf(server, rider), "Grip");
        REQUIRE(link.Step());
        CHECK(ParentOf(client, link.RemoteOf(part)).IsNull());
        CHECK(ParentOf(client, RootOf(client, link.Remote(middle))) == link.RemoteOf(part));
        CHECK(link.Matches(actor));
        (void)link.Resolve(held, false);
        link.Settle();
        CHECK((link.MatchesPart(part) && link.Matches(middle) && link.Matches(rider)));
    }
}

// 이쪽 게임 코드가 만든 고리는 떼어 푼다. 배치를 받는 component와 클래스의 계층은 떨어진 채 남지
// 않는다.
TEST(NetComponentOrder_LocalCyclesAreOpened) {
    PlacementLink link;
    World& server = link.Server();
    World& client = link.Client();
    const ObjectHandle first = link.Add();
    const ObjectHandle second = link.Add();
    const ObjectHandle part = AddMount(server, first, RootOf(server, first), Vec3d(1.0, 0.0, 0.0));
    link.Settle();
    // 이쪽에서 둘째의 루트를 그 component 아래에 둔다. 서버는 그 component를 둘째에 붙인다.
    AttachActor(client, link.Remote(second), link.RemoteOf(part));
    AttachComponent(server, part, ArmOf(server, second), "Grip");
    link.Settle();
    MoveActor(server, second, Vec3d(0.0, 30.0, 0.0));
    link.Settle();
    CHECK((link.MatchesPart(part) && link.Matches(first) && link.Matches(second)));
    CHECK(ParentOf(client, ArmOf(client, link.Remote(second))) ==
          RootOf(client, link.Remote(second)));

    // 표지가 없는 선언 component를 이쪽이 그 아래에 두었다. 다시 오지 않으므로 그것을 뗀다.
    const ObjectHandle arm = ArmOf(client, link.Remote(second));
    AttachComponent(server, part, RootOf(server, first));
    link.Settle();
    AttachComponent(client, arm, link.RemoteOf(part));
    AttachComponent(server, part, ArmOf(server, second), "Grip");
    link.Settle();
    CHECK(ParentOf(client, link.RemoteOf(part)) == arm);
    CHECK(ParentOf(client, arm).IsNull());
}

// 이쪽에 없는 component에 붙으면 그 Actor의 루트에 붙는다. 자기 Actor의 것이어도 같다.
TEST(NetComponentOrder_LostTargetsFallBackToTheRoot) {
    for (const bool own : {false, true}) {
        GameLogCounter logs(NetAllocator());
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle actor = link.Add();
        const ObjectHandle other = own ? actor : link.Add();
        const ObjectHandle part = AddArm(server, actor, RootOf(server, actor));
        const ObjectHandle target = AddMount(server, other, RootOf(server, other));
        link.Settle();
        REQUIRE(client.DestroyComponent(link.RemoteOf(target)));
        link.client.Frame();
        AttachComponent(server, part, target, "Grip");
        MoveComponent(server, part, Vec3d(6.0, 0.0, 0.0));
        link.Settle();
        const ObjectHandle mine = link.RemoteOf(part);
        CHECK(ParentOf(client, mine) == RootOf(client, link.Remote(other)));
        CHECK(IsNear(RelativeOf(client, mine).translation, Vec3d(6.0, 0.0, 0.0), LocalTolerance));
        CHECK(logs.errors == 1);
        AttachComponent(server, part, ArmOf(server, other));
        link.Settle();
        CHECK(link.MatchesPart(part));
    }
}

// 오지 않을 부모를 기다리는 것이 있는 객체를 놓으면 시작하지 않은 component는 없어지고, 시작한 것은
// 지금 자리에 남는다. 그 component에 붙은 Actor도 나타난다.
TEST(NetComponentOrder_ReleasedObjectsDropWaitingParts) {
    for (const bool started : {false, true}) {
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle actor = link.Add();
        MoveActor(server, actor, Vec3d(40.0, 0.0, 0.0));
        ObjectHandle part;
        if (started) {
            part = AddMount(server, actor, RootOf(server, actor), Vec3d(2.0, 0.0, 0.0));
        }

        link.Settle();
        const ObjectHandle late = link.Add();
        MoveActor(server, late, Vec3d(500.0, 0.0, 0.0));
        link.server.Frame();
        HeldPacket lost;
        link.Hold(lost);
        if (started) {
            AttachComponent(server, part, RootOf(server, late));
        } else {
            part = AddMount(server, actor, RootOf(server, late), Vec3d(2.0, 0.0, 0.0));
        }

        const ObjectHandle rider = link.Add();
        AttachActor(server, rider, part, "Grip");
        REQUIRE(link.Step());
        const ObjectHandle mine = link.RemoteOf(part);
        const ObjectHandle remote = link.Remote(actor);
        const ObjectHandle remoteRider = link.Remote(rider);
        REQUIRE(link.client.IsLive(remote));
        CHECK(IsActorWaiting(link, rider) != started);

        // 부모의 생성을 다시 보내기 전에 모두 놓고 부모를 없앤다.
        REQUIRE(link.server.Stop(rider, true));
        REQUIRE(link.server.Stop(actor, true));
        REQUIRE(server.DestroyActor(late));
        link.server.Frame();
        (void)link.Resolve(lost, false);
        link.Settle();
        CHECK(link.client.IsLive(remote));
        link.client.nowNs += 6 * Second;
        link.Settle(5);
        CHECK((link.client.IsLive(remote) && link.client.receiver->Find(remote).IsNull()));
        REQUIRE(link.client.IsLive(remoteRider));
        CHECK((link.client.receiver->Find(remoteRider).IsNull() &&
               client.GetActorState(remoteRider).Value() == ActorState::Playing));
        CHECK(static_cast<bool>(client.GetComponentState(mine)) == started);
        CHECK(IsNear(LocationOf(client, remote), Vec3d(40.0, 0.0, 0.0), LocalTolerance));
        if (started) {
            CHECK(ParentOf(client, mine).IsNull());
            CHECK(IsNear(ComponentLocationOf(client, mine), Vec3d(42.0, 0.0, 0.0), LocalTolerance));
            auto held = client.With<SceneComponent>(
                mine, [](SceneComponent& scene) noexcept { return scene.IsMovedByServer(); });
            CHECK((held && !held.Value()));
        }
    }
}

// 서버가 옮기고 같은 tick에 놓아도 component의 마지막 자리와 보임이 남는다.
TEST(NetComponentOrder_StoppingKeepsTheLastPlaces) {
    PlacementLink link;
    World& server = link.Server();
    World& client = link.Client();
    const ObjectHandle actor = link.Add();
    const ObjectHandle part = AddMount(server, actor, RootOf(server, actor));
    const ObjectHandle arm = ArmOf(server, actor);
    FlagComponent(server, arm);
    link.Settle();
    const ObjectHandle remote = link.Remote(actor);
    const ObjectHandle mine = link.RemoteOf(part);
    MoveComponent(server, part, Vec3d(8.0, 0.0, 0.0));
    AttachComponent(server, arm, part, "Grip");
    CHECK(server.With<SceneComponent>(
        arm, [](SceneComponent& scene) noexcept { scene.SetVisibility(false); }));
    REQUIRE(link.server.Stop(actor, true));
    link.Settle();
    REQUIRE(link.client.IsLive(remote));
    const ObjectHandle remoteArm = ArmOf(client, remote);
    CHECK(IsNear(RelativeOf(client, mine).translation, Vec3d(8.0, 0.0, 0.0), LocalTolerance));
    CHECK(ParentOf(client, remoteArm) == mine);
    for (const ObjectHandle component : {mine, remoteArm}) {
        auto seen = client.With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
            return !scene.IsMovedByServer() && scene.GetVisibleFlag() == (component == mine);
        });
        CHECK((seen && seen.Value()));
    }
}

// 배치를 끄고 같은 tick에 놓는 동안 어느 할당이 실패해도, 남은 Actor의 component는 마지막 자리와
// 보임을 가진다.
TEST(NetComponentOrder_StoppingSurvivesFailedAllocations) {
    uint32 failures = 0;
    bool failed = true;
    for (uint64 attempt = 1; failed; ++attempt) {
        REQUIRE(attempt < 1'000);
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle actor = link.Add();
        const ObjectHandle part = AddMount(server, actor, RootOf(server, actor));
        link.Settle();
        const ObjectHandle remote = link.Remote(actor);
        const ObjectHandle mine = link.RemoteOf(part);
        MoveComponent(server, part, Vec3d(8.0, 0.0, 0.0));
        CHECK(server.With<SceneComponent>(part, [](SceneComponent& scene) noexcept {
            scene.SetVisibility(false);
            return scene.SetReplicateTransform(false);
        }));
        link.server.failing.FailOnAttempt(attempt);
        (void)link.server.Stop(actor, true);
        failed = link.server.failing.Attempts() >= attempt;
        failures += failed ? 1 : 0;
        link.server.failing.DisableFailure();
        link.Settle();
        // 메모리가 없어 남기지 못한 Actor는 없앤다.
        if (!link.client.IsLive(remote)) {
            continue;
        }

        CHECK(IsNear(RelativeOf(client, mine).translation, Vec3d(8.0, 0.0, 0.0), LocalTolerance));
        auto seen = client.With<SceneComponent>(mine, [](SceneComponent& scene) noexcept {
            return !scene.IsMovedByServer() && !scene.GetVisibleFlag();
        });
        CHECK((seen && seen.Value()));
    }

    CHECK(failures > 0);
}

// component를 더하고, 옮기고, 붙이고, 끄고, 빼는 어느 할당이 실패해도 다음 단계에 맞는다. 상태
// 객체만 늦어도 component는 기본 자리에 나타나지 않는다.
TEST(NetComponentOrder_RecoversFromEveryFailedAllocation) {
    for (const bool ofWorld : {false, true}) {
        uint32 failures = 0;
        bool failed = true;
        for (uint64 attempt = 1; failed; ++attempt) {
            REQUIRE(attempt < 5'000);
            PlacementLink link;
            StartWatch watch(link);
            World& server = link.Server();
            const ObjectHandle other = link.Add();
            const ObjectHandle actor = link.Add();
            MoveActor(server, other, Vec3d(500.0, 0.0, 0.0));
            const ObjectHandle kept = AddMount(server, actor, RootOf(server, actor));
            const ObjectHandle gone = AddArm(server, actor, RootOf(server, actor));
            link.Settle();

            rocks::test::NFailAllocator& failing =
                ofWorld ? link.client.objects : link.server.failing;
            failing.FailOnAttempt(attempt);
            const ObjectHandle late = link.Add();
            const ObjectHandle arm = ArmOf(server, actor);
            FlagComponent(server, arm);
            AttachComponent(server, arm, ArmOf(server, other), "Grip");
            AttachComponent(server, kept, ArmOf(server, late), "Grip");
            const ObjectHandle added =
                AddMount(server, late, MountOf(server, other), Vec3d(0.0, 0.0, 4.0));
            const ObjectHandle plain = AddArm(server, actor, added, Vec3d(0.0, 3.0, 0.0));
            FlagComponent(server, gone, false);
            link.server.Frame();
            (void)link.Exchange();
            failed = failing.Attempts() >= attempt;
            failures += failed ? 1 : 0;
            failing.DisableFailure();
            link.Settle(4);
            CHECK((link.Matches(other) && link.Matches(actor) && link.Matches(late)));
            for (const ObjectHandle part : {kept, arm, added, plain}) {
                CHECK(link.MatchesPart(part));
            }

            CHECK((link.RemoteOf(gone).IsNull() && link.error == ErrorCode::None));
            CHECK(watch.StartedAt(link.RemoteOf(added), ComponentLocationOf(server, added)));
        }

        CHECK(failures > 5);
    }
}

} // namespace rocks::net::test::net_component_order_tests_file
