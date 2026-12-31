#include "NetPlacementTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Rotator.h>
#include <NetGame/NetComponentState.generated.h>
#include <NetReplication/NetSchema.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/RotatingMovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.h>
#include <World/SceneComponent.generated.h>
#include <WorldTestFixtures/PlacedActorFixture.generated.h>

// 루트가 아닌 component의 자리·보임·켜짐이 클라이언트에 그대로 보이는지의 시험이다(Docs/Design/
// GameNetworking 6.35·6.36절).
namespace rocks::net::test::net_component_state_tests_file {

using world_fixture::FlaggedArmActor;
using world_fixture::PlacedArm;
using world_fixture::PlacedMount;

namespace {

// 복제하는 component의 네 갈래다. 앞의 둘은 클래스가 선언한 것이고, arm에는 복제 필드가 없다.
enum class PartKind : uint8 {
    DeclaredArm,
    DeclaredMount,
    AddedArm,
    AddedMount
};

constexpr PartKind PartKinds[] = {PartKind::DeclaredArm, PartKind::DeclaredMount,
                                  PartKind::AddedArm, PartKind::AddedMount};

ObjectHandle MakePart(World& world, ObjectHandle actor, PartKind kind) noexcept {
    switch (kind) {
    case PartKind::DeclaredArm:
        FlagComponent(world, ArmOf(world, actor));
        return ArmOf(world, actor);
    case PartKind::DeclaredMount:
        return MountOf(world, actor);
    case PartKind::AddedArm:
        return AddArm(world, actor, RootOf(world, actor), Vec3d(0.0, 0.0, 30.0));
    default:
        return AddMount(world, actor, RootOf(world, actor), Vec3d(0.0, 0.0, 30.0));
    }
}

template <typename Function>
void OnScene(World& world, ObjectHandle component, Function&& function) noexcept {
    CHECK(world.With<SceneComponent>(component,
                                     [&](SceneComponent& scene) noexcept { function(scene); }));
}

void Turn(World& world, ObjectHandle component, double yaw) noexcept {
    CHECK(world.With<SceneComponent>(component, [yaw](SceneComponent& scene) noexcept {
        return scene.SetRelativeRotation(Rotator<double>(0.0, yaw, 0.0).ToQuaternion());
    }));
}

void SetFollows(World& world, ObjectHandle component, bool follows) noexcept {
    CHECK(world.With<SceneComponent>(component, [follows](SceneComponent& scene) noexcept {
        return scene.SetReplicateTransform(follows);
    }));
}

void SetRoot(World& world, ObjectHandle actor, ObjectHandle component) noexcept {
    CHECK(world.With<Actor>(
        actor, [component](Actor& value) noexcept { return value.SetRootComponent(component); }));
}

bool IsVisible(World& world, ObjectHandle component) noexcept {
    bool visible = false;
    OnScene(world, component,
            [&](SceneComponent& scene) noexcept { visible = scene.GetVisibleFlag(); });
    return visible;
}

bool IsHeld(World& world, ObjectHandle component) noexcept {
    bool held = false;
    OnScene(world, component,
            [&](SceneComponent& scene) noexcept { held = scene.IsMovedByServer(); });
    return held;
}

// component를 돌리는 이동 component를 더한다. 서버는 모르는 것이다.
void AddSpin(World& world, ObjectHandle actor, ObjectHandle component) noexcept {
    auto spin = world.AddComponent<RotatingMovementComponent>(actor);
    REQUIRE(spin);
    CHECK(world.With<RotatingMovementComponent>(
        spin.Value(), [component](RotatingMovementComponent& movement) noexcept {
            return movement.SetUpdatedComponent(component);
        }));
}

// 한 frame 사이에 돌았는지다.
bool Turns(World& world, ClientWorld& client, ObjectHandle component) noexcept {
    const Quatd before = RelativeOf(world, component).rotation;
    client.Frame();
    return AngularDistance(before, RelativeOf(world, component).rotation) > 0.01;
}

} // namespace

// 쓰다가 어디서 메모리가 모자라도 다음 송신에 맞는다. 쓰지 못한 것은 적힌 그대로 되돌려 적는다.
TEST(NetComponentState_FailedWritesAreRetried) {
    uint32 returns = 0;
    bool reached = true;
    for (uint64 attempt = 1; reached; ++attempt) {
        REQUIRE(attempt < 2'000);
        PlacementLink link;
        World& server = link.Server();
        const ObjectHandle actor = link.Add();
        const ObjectHandle other = link.Add();
        const ObjectHandle mounts[] = {MountOf(server, actor), MountOf(server, other)};
        link.Settle();
        REQUIRE((link.MatchesPart(mounts[0]) && link.MatchesPart(mounts[1])));
        AttachComponent(server, mounts[0], ArmOf(server, actor), "Grip");
        SetFollows(server, mounts[1], false);
        link.server.failing.FailOnAttempt(attempt);
        link.server.Send();
        reached = link.server.failing.Attempts() >= attempt;
        link.server.failing.DisableFailure();
        Array<MovedComponent> returned(link.server.allocator);
        REQUIRE(server.TakeMovedComponents(returned));
        for (const MovedComponent& moved : returned) {
            CHECK(moved.isRelinked);
            server.MarkComponentMoved(moved);
        }

        returns += returned.IsEmpty() ? 0 : 1;
        link.Settle();
        CHECK((link.MatchesPart(mounts[0]) && link.MatchesPart(mounts[1])));
        CHECK(!IsHeld(link.Client(), link.RemoteOf(mounts[1])));
    }

    CHECK(returns != 0);
}

// 어느 갈래든 옮기고, 돌리고, 다른 component·socket·Actor에 붙이고, 떼고, 숨기고, 끄면 그대로
// 보인다. 처음부터 있던 것도, 있던 Actor에 더한 것도 같다.
TEST(NetComponentState_EveryKindFollows) {
    for (const PartKind kind : PartKinds) {
        for (const bool known : {false, true}) {
            GameLogCounter logs(NetAllocator());
            PlacementLink link;
            // 엔진이 받은 것을 옮기는 일은 이쪽 코드의 쓰기로 보이지 않는다.
            link.client.Open({.warnClientWrites = true});
            World& server = link.Server();
            const ObjectHandle other = link.Add();
            const ObjectHandle actor = link.Add();
            MoveActor(server, other, Vec3d(500.0, 0.0, 0.0));
            if (known) {
                link.Settle();
            }

            const ObjectHandle part = MakePart(server, actor, kind);
            const ObjectHandle sibling =
                kind == PartKind::DeclaredArm ? MountOf(server, actor) : ArmOf(server, actor);
            const auto matches = [&]() noexcept {
                return link.Step() && link.MatchesPart(part) && link.Matches(actor);
            };
            CHECK(matches());

            MoveComponent(server, part, Vec3d(10.0, 20.0, 30.0));
            CHECK(matches());
            Turn(server, part, 40.0);
            OnScene(server, part, [](SceneComponent& scene) noexcept {
                CHECK(scene.SetRelativeScale(Vec3d(2.0, 1.0, 0.5)));
            });
            CHECK(matches());
            MoveActor(server, actor, Vec3d(0.0, 80.0, 0.0));
            CHECK(matches());

            const ObjectHandle targets[] = {sibling, ArmOf(server, other), RootOf(server, other),
                                            MountOf(server, other), RootOf(server, actor)};
            for (const ObjectHandle target : targets) {
                for (const StringView socket : {StringView("Grip"), StringView()}) {
                    // PlacedRoot에는 socket이 없다.
                    const bool arm =
                        target != RootOf(server, other) && target != RootOf(server, actor);
                    AttachComponent(server, part, target, arm ? socket : StringView());
                    CHECK(matches());
                    MoveActor(server, other, LocationOf(server, other) + Vec3d(0.0, 0.0, 7.0));
                    CHECK(matches());
                }
            }

            DetachComponent(server, part);
            CHECK(matches());
            MoveComponent(server, part, Vec3d(-5.0, 6.0, 7.0));
            MoveActor(server, actor, Vec3d(1.0, 2.0, 3.0));
            CHECK(matches());
            AttachComponent(server, part, ArmOf(server, other), "Grip");
            CHECK(matches());

            for (const bool on : {false, true}) {
                OnScene(server, part,
                        [on](SceneComponent& scene) noexcept { scene.SetVisibility(on); });
                CHECK(matches());
                OnScene(server, part,
                        [on](SceneComponent& scene) noexcept { scene.SetHiddenInGame(!on); });
                CHECK(matches());
                CHECK(server.With<Component>(
                    part, [on](Component& value) noexcept { return value.SetEnabled(on); }));
                CHECK(matches());
            }

            CHECK((logs.warnings == 0 && logs.errors == 0 && logs.replicationErrors == 0));
            CHECK((logs.replicationWarnings == 0 && link.error == ErrorCode::None));
            CHECK(link.Client().Objects().Stats().netWatchedObjects > 0);
        }
    }
}

// 붙은 부모가 그대로면 움직이는 component와 붙은 Actor의 자리도 작업이 담는다. 포탑과 문이 매 tick
// 게임 스레드에 남으면 안 된다.
TEST(NetComponentState_MovingPartsAreSharedWork) {
    PlacementLink link;
    link.client.Open({});
    World& server = link.Server();
    const ObjectHandle mother = link.Add();
    const ObjectHandle rider = link.Add();
    const ObjectHandle part = MakePart(server, mother, PartKind::DeclaredArm);
    AttachComponent(server, RootOf(server, rider), ArmOf(server, mother), "Grip");
    link.Settle();
    for (uint32 pass = 1; pass <= 3; ++pass) {
        MoveComponent(server, part, Vec3d(10.0 * pass, 20.0, 30.0));
        MoveComponent(server, RootOf(server, rider), Vec3d(0.0, 5.0 * pass, 0.0));
        link.server.Frame();
        link.server.Send();
        const NetCaptureResult& made = link.server.Server().LastCapture();
        CHECK((made.fields >= 2 && made.shared == made.fields));
        CHECK((link.Step() && link.MatchesPart(part) && link.Matches(rider)));
    }
}

// SceneComponent가 아니고 복제 필드도 없는 것은 있음과 켜짐이 간다.
TEST(NetComponentState_PlainComponentsAppear) {
    GameLogCounter logs(NetAllocator());
    PlacementLink link;
    link.client.Open({.warnClientWrites = true});
    World& server = link.Server();
    const ObjectHandle actor = link.Add();
    link.Settle();
    auto spin = server.AddComponent<RotatingMovementComponent>(actor);
    REQUIRE(spin);
    CHECK(link.Step());
    CHECK(link.RemoteOf(spin.Value()).IsNull());
    FlagComponent(server, spin.Value());
    CHECK((link.Step() && link.MatchesPart(spin.Value())));
    // 두 쪽에 모두 있어도 이쪽 것은 루트를 돌리지 않는다.
    const ObjectHandle mine = link.Remote(actor);
    CHECK(!Turns(link.Client(), link.client, RootOf(link.Client(), mine)));
    CHECK((link.Step() && link.Matches(actor)));
    for (const bool on : {false, true}) {
        CHECK(server.With<Component>(
            spin.Value(), [on](Component& value) noexcept { return value.SetEnabled(on); }));
        CHECK((link.Step() && link.MatchesPart(spin.Value()) && link.Matches(actor)));
    }

    const ObjectHandle copy = link.RemoteOf(spin.Value());
    FlagComponent(server, spin.Value(), false);
    link.Settle();
    CHECK((!link.Client().GetComponentState(copy) && link.Matches(actor)));
    CHECK((logs.warnings == 0 && logs.errors == 0 && logs.replicationErrors == 0));
    CHECK(logs.replicationWarnings == 0);
}

// 표지는 실행 중에 켜고 끌 수 있다. 끄면 선언된 것은 이쪽 것이 되어 남고, 더한 것은 없어진다.
TEST(NetComponentState_TheFlagCanChange) {
    for (const bool declared : {true, false}) {
        GameLogCounter logs(NetAllocator());
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle actor = link.Add();
        const ObjectHandle arm =
            declared ? ArmOf(server, actor)
                     : AddArm(server, actor, RootOf(server, actor), Vec3d(9.0, 0.0, 0.0), false);
        link.Settle();
        CHECK(declared == !link.RemoteOf(arm).IsNull());
        for (uint32 round = 0; round < 3; ++round) {
            FlagComponent(server, arm);
            MoveComponent(server, arm, Vec3d(20.0 + round, 0.0, 0.0));
            link.Settle();
            CHECK(link.MatchesPart(arm));
            const ObjectHandle mine = link.RemoteOf(arm);
            CHECK((IsHeld(client, mine) && client.IsComponentReceived(mine)));

            FlagComponent(server, arm, false);
            MoveComponent(server, arm, Vec3d(-20.0, 0.0, 0.0));
            OnScene(server, arm, [round](SceneComponent& scene) noexcept {
                scene.SetVisibility(round % 2 != 0);
            });
            link.Settle();
            if (declared) {
                CHECK((!IsHeld(client, mine) && !client.IsComponentReceived(mine)));
                CHECK(IsNear(RelativeOf(client, mine).translation, Vec3d(20.0 + round, 0.0, 0.0),
                             LocalTolerance));
                CHECK(IsVisible(client, mine) == (round != 1));
                // 이쪽이 옮겨도 된다.
                MoveComponent(client, mine, Vec3d(1.0, 1.0, 1.0));
                link.Settle();
                CHECK(RelativeOf(client, mine).translation == Vec3d(1.0, 1.0, 1.0));
            } else {
                CHECK((link.RemoteOf(arm).IsNull() && !client.GetComponentState(mine)));
            }
        }

        // 복제 필드가 있는 클래스는 표지와 관계없이 간다.
        FlagComponent(server, MountOf(server, actor), false);
        MoveComponent(server, MountOf(server, actor), Vec3d(3.0, 3.0, 3.0));
        link.Settle();
        CHECK(link.MatchesPart(MountOf(server, actor)));
        CHECK((logs.warnings == 0 && logs.errors == 0 && logs.replicationErrors == 0));
    }
}

// 선언한 component가 클래스의 기본값으로 표지를 가졌어도 서버가 끄면 이쪽 것이다. 양쪽에 하나씩
// 있는 것이 맞으므로 이쪽에서 만든 것으로 알리지 않는다.
TEST(NetComponentState_DeclaredFlagsMayBeOff) {
    for (const bool on : {true, false}) {
        GameLogCounter logs(NetAllocator());
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle actor = link.Add(ObjectTypeIdOf<FlaggedArmActor>());
        const ObjectHandle arm = ArmOf(server, actor);
        FlagComponent(server, arm, on);
        MoveComponent(server, arm, Vec3d(31.0, 0.0, 0.0));
        link.Settle();
        const ObjectHandle mine = ArmOf(client, link.Remote(actor));
        REQUIRE(!mine.IsNull());
        CHECK((IsHeld(client, mine) == on && client.IsComponentReceived(mine) == on));
        CHECK(link.MatchesPart(arm) == on);
        CHECK((logs.warnings == 0 && logs.errors == 0 && logs.replicationErrors == 0));
    }
}

// 이쪽에 없는 component에 붙었으면 있는 것 가운데 가장 가까운 조상에 붙는다. 사이의 것이 움직이거나
// 떨어져 나왔거나 다른 Actor에 붙었거나 부모를 따르지 않아도 자리가 맞는다.
TEST(NetComponentState_UnnamedParentsAreSkipped) {
    enum class Between : uint8 {
        UnderRoot,
        Detached,
        UnderOther,
        Absolute,
        Two
    };
    for (const Between between : {Between::UnderRoot, Between::Detached, Between::UnderOther,
                                  Between::Absolute, Between::Two}) {
        GameLogCounter logs(NetAllocator());
        PlacementLink link;
        World& server = link.Server();
        const ObjectHandle other = link.Add();
        const ObjectHandle actor = link.Add();
        MoveActor(server, other, Vec3d(0.0, 600.0, 0.0));
        Turn(server, RootOf(server, actor), 25.0);
        const Vec3d offset(40.0, 5.0, 0.0);
        ObjectHandle middle = AddArm(server, actor, RootOf(server, actor), offset, false);
        const ObjectHandle first = middle;
        if (between == Between::Detached) {
            DetachComponent(server, middle);
        } else if (between == Between::UnderOther) {
            AttachComponent(server, middle, ArmOf(server, other), "Grip");
        } else if (between == Between::Absolute) {
            OnScene(server, middle, [](SceneComponent& scene) noexcept {
                CHECK(scene.SetAbsolute(true, true, true));
            });
        } else if (between == Between::Two) {
            middle = AddArm(server, actor, middle, offset, false);
        }

        Turn(server, first, 30.0);
        const ObjectHandle part = AddArm(server, actor, middle, Vec3d(5.0, 0.0, 0.0));
        AttachComponent(server, part, middle, "Grip");
        const auto matches = [&]() noexcept { return link.Step() && link.MatchesPart(part); };
        CHECK(matches());
        MoveComponent(server, first, Vec3d(-15.0, 0.0, 60.0));
        CHECK(matches());
        MoveActor(server, actor, Vec3d(70.0, 0.0, 0.0));
        CHECK(matches());
        MoveActor(server, other, Vec3d(0.0, 900.0, 0.0));
        CHECK(matches());
        MoveComponent(server, part, Vec3d(1.0, 2.0, 3.0));
        CHECK(matches());
        CHECK((logs.warnings == 1 && logs.errors == 0));

        // 사이의 것도 복제하면 거기에 붙는다.
        FlagComponent(server, middle);
        link.Settle();
        CHECK((link.MatchesPart(middle) && link.MatchesPart(part)));
        CHECK(ParentOf(link.Client(), link.RemoteOf(part)) == link.RemoteOf(middle));
        FlagComponent(server, middle, false);
        link.Settle();
        CHECK((link.RemoteOf(middle).IsNull() && link.MatchesPart(part)));
    }
}

// 이쪽이 숨긴 것은 다른 값이 와도 숨은 채다. 서버의 보임이 바뀌면 그 값이 된다.
TEST(NetComponentState_LocalHidingIsKept) {
    PlacementLink link;
    World& server = link.Server();
    World& client = link.Client();
    const ObjectHandle actor = link.Add();
    const ObjectHandle arm = ArmOf(server, actor);
    FlagComponent(server, arm);
    link.Settle();
    const ObjectHandle mine = link.RemoteOf(arm);
    OnScene(client, mine, [](SceneComponent& scene) noexcept { scene.SetVisibility(false); });
    MoveComponent(server, arm, Vec3d(1.0, 0.0, 0.0));
    link.Settle();
    CHECK(!IsVisible(client, mine));
    MoveComponent(server, MountOf(server, actor), Vec3d(2.0, 0.0, 0.0));
    OnScene(server, arm, [](SceneComponent& scene) noexcept { scene.SetHiddenInGame(true); });
    link.Settle();
    CHECK(!IsVisible(client, mine));
    for (const bool visible : {false, true}) {
        OnScene(server, arm,
                [visible](SceneComponent& scene) noexcept { scene.SetVisibility(visible); });
        link.Settle();
        CHECK(IsVisible(client, mine) == visible);
    }

    CHECK(link.MatchesPart(arm));
}

// 두 쪽의 OnAwake가 똑같이 숨기고, 서버의 게임이 나중에 다시 보인다. 이쪽의 OnAwake가 받은 값을
// 덮어도 받은 대로 보인다. 그 뒤에 이쪽이 숨긴 것은 그대로다.
TEST(NetComponentState_StartingDoesNotHideShownParts) {
    for (const PartKind kind : {PartKind::DeclaredMount, PartKind::AddedMount}) {
        for (const bool known : {false, true}) {
            PlacementLink link;
            World& server = link.Server();
            World& client = link.Client();
            PlacedMount::SetAwakeHook(
                [](PlacedMount& mount, void*) noexcept {
                    mount.SetVisibility(false);
                    mount.SetHiddenInGame(true);
                    return Result<void>::Success();
                },
                nullptr);
            const ObjectHandle actor = link.Add();
            if (known) {
                link.Settle();
            }

            const ObjectHandle part = MakePart(server, actor, kind);
            CHECK(!IsVisible(server, part));
            OnScene(server, part, [](SceneComponent& scene) noexcept {
                scene.SetVisibility(true);
                scene.SetHiddenInGame(false);
            });
            link.Settle();
            PlacedMount::SetAwakeHook(nullptr, nullptr);
            CHECK(link.MatchesPart(part));
            const ObjectHandle mine = link.RemoteOf(part);
            CHECK(IsVisible(client, mine));

            OnScene(client, mine,
                    [](SceneComponent& scene) noexcept { scene.SetVisibility(false); });
            MoveComponent(server, part, Vec3d(3.0, 0.0, 0.0));
            link.Settle();
            CHECK(!IsVisible(client, mine));
        }
    }
}

// 붙을 곳을 기다리는 동안에는 지금 자리에 서 있고, 서버가 숨긴 것은 그동안에도 숨는다.
TEST(NetComponentState_WaitingPartsAreStillHidden) {
    for (const PartKind kind : PartKinds) {
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle actor = link.Add();
        const ObjectHandle part = MakePart(server, actor, kind);
        link.Settle();
        const ObjectHandle late = link.Add();
        MoveActor(server, late, Vec3d(900.0, 0.0, 0.0));
        link.server.Frame();
        HeldPacket lost;
        link.Hold(lost);
        const ObjectHandle mine = link.RemoteOf(part);
        const Vec3d before = ComponentLocationOf(client, mine);
        AttachComponent(server, part, ArmOf(server, late), "Grip");
        OnScene(server, part, [](SceneComponent& scene) noexcept { scene.SetVisibility(false); });
        REQUIRE(link.Step());
        MoveActor(server, actor, Vec3d(0.0, 50.0, 0.0));
        REQUIRE(link.Step());
        CHECK((ParentOf(client, mine).IsNull() && IsHeld(client, mine)));
        CHECK((IsNear(ComponentLocationOf(client, mine), before, 1.0e-6) &&
               !IsVisible(client, mine)));
        CHECK(link.Matches(actor));
        (void)link.Resolve(lost, false);
        link.Settle();
        CHECK((link.Matches(late) && link.MatchesPart(part)));
    }
}

// 배치를 끈 것은 끈 때의 자리에 한 번 놓이고 그 뒤는 이쪽 것이다. 보임은 계속 온다. 처음부터 다시
// 와도, 다른 것을 끄고 켜도 튀지 않는다. 늦게 들어온 연결은 그때의 자리를 본다.
TEST(NetComponentState_SwitchedOffPartsAreLocal) {
    for (const PartKind kind : PartKinds) {
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle actor = link.Add();
        const ObjectHandle part = MakePart(server, actor, kind);
        link.Settle();
        const ObjectHandle mine = link.RemoteOf(part);
        MoveComponent(server, part, Vec3d(40.0, 0.0, 0.0));
        SetFollows(server, part, false);
        link.Settle();
        CHECK(!IsHeld(client, mine));
        CHECK(IsNear(RelativeOf(client, mine).translation, Vec3d(40.0, 0.0, 0.0), LocalTolerance));

        const Vec3d local(7.0, 0.0, 0.0);
        MoveComponent(client, mine, local);
        MoveComponent(server, part, Vec3d(55.0, 0.0, 0.0));
        OnScene(server, part, [](SceneComponent& scene) noexcept { scene.SetVisibility(false); });
        link.Settle();
        CHECK((RelativeOf(client, mine).translation == local && link.MatchesPart(part)));

        const ObjectHandle sibling =
            kind == PartKind::DeclaredArm ? MountOf(server, actor) : ArmOf(server, actor);
        FlagComponent(server, sibling);
        for (const bool follows : {false, true}) {
            SetFollows(server, sibling, follows);
            link.Settle();
            CHECK(RelativeOf(client, mine).translation == local);
        }

        link.server.Server().Resend(link.connection, link.server.Find(actor));
        link.Settle();
        CHECK((RelativeOf(client, mine).translation == local && !IsHeld(client, mine)));

        OtherClient late(link.server);
        REQUIRE(link.Step());
        late.Receive();
        World& second = *late.client.world;
        const NetObjectId id = link.server.Find(actor);
        ObjectHandle other;
        if (kind == PartKind::DeclaredArm) {
            other = ArmOf(second, late.client.Find(id));
        } else {
            const Span<const NetObjectPart> parts = link.server.Server().Parts(id);
            for (usize index = 1; index < parts.Size(); ++index) {
                other = parts[index].object == part
                            ? late.client.FindPart(id, static_cast<uint32>(index))
                            : other;
            }
        }

        CHECK((!IsHeld(second, other) && !IsVisible(second, other)));
        CHECK(IsNear(RelativeOf(second, other).translation, Vec3d(55.0, 0.0, 0.0), LocalTolerance));

        SetFollows(server, part, true);
        link.Settle();
        CHECK((IsHeld(client, mine) && link.MatchesPart(part)));
    }
}

// 다른 Actor에 붙은 것의 배치를 끄면 월드 자리에 놓인다. 그 Actor를 기다리지 않는다.
TEST(NetComponentState_SwitchedOffPartsDoNotWait) {
    PlacementLink link;
    World& server = link.Server();
    World& client = link.Client();
    const ObjectHandle late = link.Add();
    MoveActor(server, late, Vec3d(900.0, 0.0, 0.0));
    link.server.Frame();
    HeldPacket lost;
    link.Hold(lost);
    const ObjectHandle actor = link.Add();
    const ObjectHandle part = AddMount(server, actor, RootOf(server, late), Vec3d(1.0, 0.0, 0.0));
    REQUIRE(link.Step());
    CHECK(!link.MatchesPart(part));
    SetFollows(server, part, false);
    REQUIRE(link.Step());
    CHECK(link.MatchesPart(part));
    const ObjectHandle mine = link.RemoteOf(part);
    CHECK((ParentOf(client, mine).IsNull() && !IsHeld(client, mine)));
    CHECK(IsNear(ComponentLocationOf(client, mine), Vec3d(901.0, 0.0, 0.0), LocalTolerance));
    (void)link.Resolve(lost, false);
    link.Settle();
    CHECK((link.Matches(late) && ParentOf(client, mine).IsNull()));
}

// 이쪽의 이동 component는 서버가 옮기는 동안 서 있다. 표지를 끄거나 Actor를 놓으면 다시 돈다.
TEST(NetComponentState_LocalMoversStop) {
    PlacementLink link;
    World& server = link.Server();
    World& client = link.Client();
    const ObjectHandle actor = link.Add();
    const ObjectHandle arm = ArmOf(server, actor);
    link.Settle();
    const ObjectHandle remote = link.Remote(actor);
    const ObjectHandle mine = ArmOf(client, remote);
    AddSpin(client, remote, mine);
    client.FlushDeferredEditEffects();
    link.client.Frame();
    CHECK(Turns(client, link.client, mine));

    FlagComponent(server, arm);
    link.Settle();
    CHECK((link.MatchesPart(arm) && !Turns(client, link.client, mine)));
    Turn(server, arm, 90.0);
    link.Settle();
    CHECK(link.MatchesPart(arm));
    FlagComponent(server, arm, false);
    link.Settle();
    CHECK(Turns(client, link.client, mine));

    FlagComponent(server, arm);
    link.Settle();
    CHECK(!Turns(client, link.client, mine));
    REQUIRE(link.server.Stop(actor, true));
    link.Settle();
    REQUIRE(link.client.IsLive(remote));
    CHECK(!IsHeld(client, mine));
    CHECK(Turns(client, link.client, mine));
}

// 서버와 이쪽이 루트를 다른 때에 바꿔도 루트의 배치와 component의 배치가 다투지 않는다.
TEST(NetComponentState_RootsChangeAtDifferentTimes) {
    for (const bool clientFirst : {false, true}) {
        GameLogCounter logs(NetAllocator());
        PlacementLink link;
        World& server = link.Server();
        World& client = link.Client();
        const ObjectHandle actor = link.Add();
        const ObjectHandle base = RootOf(server, actor);
        const ObjectHandle arm = AddArm(server, actor, {}, Vec3d(50.0, 0.0, 0.0));
        link.Settle();
        const ObjectHandle remote = link.Remote(actor);
        const ObjectHandle remoteBase = RootOf(client, remote);
        const ObjectHandle mine = link.RemoteOf(arm);
        CHECK(link.MatchesPart(arm));

        for (const bool toArm : {true, false}) {
            const auto change = [&](bool onClient) noexcept {
                if (onClient) {
                    SetRoot(client, remote, toArm ? mine : remoteBase);
                } else {
                    SetRoot(server, actor, toArm ? arm : base);
                }
            };
            change(clientFirst);
            link.Settle();
            // 이쪽의 루트는 언제나 서버의 루트 자리에 있다.
            CHECK(IsNear(LocationOf(client, remote), LocationOf(server, actor), LocalTolerance));
            CHECK(IsHeld(client, RootOf(client, remote)));
            change(!clientFirst);
            MoveComponent(server, arm, Vec3d(50.0, toArm ? 10.0 : 20.0, 0.0));
            link.Settle();
            CHECK((link.Matches(actor) && link.MatchesPart(arm)));
            CHECK(RootOf(client, remote) == (toArm ? mine : remoteBase));
            // 이제 루트가 아니고 배치를 받지도 않는 것은 이쪽 것이다.
            CHECK((!toArm || !IsHeld(client, remoteBase)));
        }

        CHECK((logs.warnings == 0 && logs.errors == 0));
    }
}

// 배치를 끈 Actor의 루트에 표지를 켜도 루트는 이쪽이 옮긴다. 보임만 온다.
TEST(NetComponentState_RootsOfLocalActorsStayLocal) {
    PlacementLink link;
    World& server = link.Server();
    World& client = link.Client();
    const ObjectHandle actor = link.Add();
    REQUIRE(link.SetFollows(actor, false));
    FlagComponent(server, RootOf(server, actor));
    link.Settle();
    const ObjectHandle remote = link.Remote(actor);
    const ObjectHandle root = RootOf(client, remote);
    CHECK((!IsHeld(client, root) && client.IsComponentReceived(root)));
    MoveActor(client, remote, Vec3d(4.0, 0.0, 0.0));
    OnScene(server, RootOf(server, actor),
            [](SceneComponent& scene) noexcept { scene.SetVisibility(false); });
    link.Settle();
    CHECK((!IsVisible(client, root) && !IsHeld(client, root)));
    CHECK(LocationOf(client, remote) == Vec3d(4.0, 0.0, 0.0));
}

// 자기 복제 필드가 없는 component 클래스는 타입 표에 들지 않는다. 한쪽에만 있어도 두 쪽의 번호가
// 어긋나지 않는다.
TEST(NetComponentState_PlainClassesAreNotListed) {
    PlacementLink link;
    const NetReplicatedTypes& types = link.server.replication->Types();
    CHECK(types.Table().Find(ObjectTypeIdOf<PlacedArm>()) == NetSchemaTable::NotFound);
    CHECK(types.Table().Find(ObjectTypeIdOf<RotatingMovementComponent>()) ==
          NetSchemaTable::NotFound);
    CHECK(types.Table().Find(ObjectTypeIdOf<PlacedMount>()) != NetSchemaTable::NotFound);
    // 그런 것을 모두 대신하는 하나다. 그것 자체를 부분으로 치지는 않는다.
    CHECK(types.Table().Find(ObjectTypeIdOf<Component>()) != NetSchemaTable::NotFound);
    CHECK(!types.Contains(ObjectTypeIdOf<Component>()));
}

// 부분이 다 차면 나머지는 더하지 않고 하나마다 한 번 알린다. component나 상태 객체 하나만 남지
// 않는다. 자리가 나면 다시 더할 수 있다.
TEST(NetComponentState_PartsAreLimited) {
    for (const bool odd : {false, true}) {
        GameLogCounter logs(NetAllocator());
        PlacementLink link;
        World& server = link.Server();
        const ObjectHandle actor = link.Add();
        if (odd) {
            auto plain = server.AddComponent<RotatingMovementComponent>(actor);
            REQUIRE(plain);
            CHECK(server.With<Component>(
                plain.Value(), [](Component& value) noexcept { return value.SetEnabled(false); }));
            FlagComponent(server, plain.Value());
        }

        constexpr uint32 Count = 130;
        Array<ObjectHandle> arms(link.server.allocator);
        for (uint32 index = 0; index < Count; ++index) {
            REQUIRE(arms.TryPushBack(
                AddArm(server, actor, RootOf(server, actor), Vec3d(1.0 * index, 0.0, 0.0))));
        }

        link.Settle();
        const usize parts = link.server.Server().Parts(link.server.Find(actor)).Size();
        CHECK(parts == NetMaxObjectParts - (odd ? 1 : 0));
        uint32 shown = 0;
        for (const ObjectHandle arm : arms) {
            if (link.server.Has(arm)) {
                ++shown;
                CHECK(link.MatchesPart(arm));
            }
        }

        CHECK((shown > 100 && shown < Count && logs.errors == Count - shown));
        REQUIRE((link.server.Has(arms[0]) && !link.server.Has(arms[Count - 1])));
        REQUIRE(server.DestroyComponent(arms[0]));
        link.Settle();
        FlagComponent(server, arms[Count - 1], false);
        FlagComponent(server, arms[Count - 1]);
        link.Settle();
        CHECK(link.MatchesPart(arms[Count - 1]));
        CHECK((link.Matches(actor) && link.error == ErrorCode::None));
    }
}

} // namespace rocks::net::test::net_component_state_tests_file
