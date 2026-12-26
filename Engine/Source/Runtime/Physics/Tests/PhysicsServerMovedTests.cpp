// 서버가 위치를 정하는 Actor의 물리다(Docs/Design/EngineRuntime 44.15절, 게임 네트워킹 6.33절):
// 시뮬레이션하지 않고 제자리에 있음, 붙은 것이 떨어지지 않음, 용접이 서버와 같음, 놓으면 받은
// 속도로 다시 움직임. World·컴포넌트 공개 API만 쓰므로 Modular 시험에서도 돈다.
#include "PhysicsBodyFixture.h"

#include <Base/InitializerList.h>
#include <Core/Math/Rotator.h>
#include <World/ActorPlacement.h>
#include <World/Physics/PhysicsSpringComponent.generated.h>
#include <World/Physics/PhysicsSpringComponent.h>

using namespace rocks;
namespace physics_server_moved_tests_file {

using namespace physics_test_support;

namespace {

constexpr double BoxHalf = 20.0;
constexpr double FloatHeight = 500.0;
constexpr double RiderOffset = 100.0;

struct BoxOptions {
    bool simulate = true;
    bool autoWeld = false;
    CollisionEnabled collision = CollisionEnabled::QueryAndPhysics;
};

struct Scene {
    explicit Scene(BodyWorldFixture& owner) noexcept
        : fixture(owner), ready(owner.registered && owner.world && owner.world->Initialize() &&
                                owner.world->BeginPlay()) {
    }

    // at에 둔 상자 하나를 루트로 가진 Actor다. received면 서버가 옮긴다. 루트를 돌려준다.
    ObjectHandle Box(const Vec3d& at, bool received, const BoxOptions& options = {}) noexcept {
        World& world = *fixture.world;
        auto actor = world.SpawnActorDeferred<PhysicsTestActor>();
        if (!actor || (received && !world.MarkActorReceived(actor.Value()))) {
            return {};
        }

        const ObjectHandle box = Add(actor.Value(), at, options);
        auto rooted = world.With<Actor>(
            actor.Value(), [box](Actor& value) noexcept { return value.SetRootComponent(box); });
        if (!rooted || (received && !world.SetActorMovedByServer(actor.Value(), true))) {
            return {};
        }

        return world.FinishSpawning(actor.Value()) ? box : ObjectHandle{};
    }

    ObjectHandle Add(ObjectHandle actor, const Vec3d& at, const BoxOptions& options) noexcept {
        auto box = fixture.world->AddComponent<BoxComponent>(actor);
        CHECK(box);
        CHECK(box &&
              Apply<BoxComponent>(*fixture.world, box.Value(), [&](BoxComponent& value) noexcept {
                  (void)value.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
                  (void)value.SetRelativeLocation(at);
                  (void)value.SetCollisionEnabled(options.collision);
                  value.SetSimulatePhysics(options.simulate);
                  value.SetLinearDamping(0.0f);
                  value.SetAutoWeld(options.autoWeld);
              }));
        return box ? box.Value() : ObjectHandle{};
    }

    ObjectHandle ActorOf(ObjectHandle component) noexcept {
        ObjectHandle owner;
        CHECK(Apply<PrimitiveComponent>(
            *fixture.world, component,
            [&](PrimitiveComponent& value) noexcept { owner = value.GetOwner(); }));
        return owner;
    }

    // 서버의 배치를 받는다. parent가 null이면 월드 자리다.
    void Place(ObjectHandle component, ObjectHandle parent, const Vec3d& at, bool welded) noexcept {
        ReceivedPlacement placement;
        placement.parent = parent;
        placement.transform = Transform(Quatd::Identity(), at, Vec3d::One());
        placement.welded = welded;
        CHECK(Apply<PrimitiveComponent>(*fixture.world, component,
                                        [&](PrimitiveComponent& value) noexcept {
                                            CHECK(value.ApplyReceivedPlacement(placement));
                                        }));
    }

    ObjectHandle WeldRoot(ObjectHandle component) noexcept {
        ObjectHandle root;
        CHECK(Apply<PrimitiveComponent>(
            *fixture.world, component,
            [&](PrimitiveComponent& value) noexcept { root = value.WeldRoot(); }));
        return root;
    }

    bool Simulates(ObjectHandle component) noexcept {
        bool simulating = false;
        CHECK(Apply<PrimitiveComponent>(
            *fixture.world, component,
            [&](PrimitiveComponent& value) noexcept { simulating = value.IsSimulatingPhysics(); }));
        return simulating;
    }

    // 게임이 켜 둔 설정값이다.
    bool SetToSimulate(ObjectHandle component) noexcept {
        bool simulate = false;
        CHECK(Apply<PrimitiveComponent>(*fixture.world, component,
                                        [&](PrimitiveComponent& value) noexcept {
                                            simulate = value.GetBodySettings().simulatePhysics;
                                        }));
        return simulate;
    }

    void SetCollision(ObjectHandle component, CollisionEnabled enabled) noexcept {
        CHECK(Apply<PrimitiveComponent>(*fixture.world, component,
                                        [&](PrimitiveComponent& value) noexcept {
                                            CHECK(value.SetCollisionEnabled(enabled));
                                        }));
    }

    bool IsAt(ObjectHandle component, const Vec3d& at) noexcept {
        return Near((fixture.ComponentPose(component).translation - at).Length(), 0.0,
                    PositionTolerance);
    }

    BodyWorldFixture& fixture;
    bool ready;
};

} // namespace

// 켜 둔 상자도 받는 동안 떨어지지 않는다. 놓으면 받은 속도로 떨어진다. 이쪽에서 만든 것은 그대로
// 떨어진다.
TEST(PhysicsServerMoved_BoxWaitsForTheServer) {
    BodyWorldFixture fixture;
    Scene scene(fixture);
    REQUIRE(scene.ready);
    World& world = *fixture.world;
    const Vec3d start(0.0, 0.0, FloatHeight);
    const ObjectHandle box = scene.Box(start, true);
    const ObjectHandle local = scene.Box(Vec3d(SideOffset, 0.0, FloatHeight), false);
    REQUIRE(!box.IsNull() && !local.IsNull());
    const ObjectHandle actor = scene.ActorOf(box);
    fixture.Step(FallSteps);
    CHECK(scene.IsAt(box, start) && !scene.IsAt(local, Vec3d(SideOffset, 0.0, FloatHeight)));
    CHECK(!scene.Simulates(box) && scene.SetToSimulate(box));
    // 다시 켜도 시뮬레이션하지 않는다.
    CHECK(Apply<PrimitiveComponent>(world, box, [](PrimitiveComponent& value) noexcept {
        value.SetSimulatePhysics(false);
        value.SetSimulatePhysics(true);
        value.WakeRigidBody();
    }));
    const Vec3d velocity(120.0, 0.0, 0.0);
    world.SetReceivedVelocity(actor, velocity);
    fixture.Step(FallSteps);
    // kinematic body에 속도를 주면 그만큼 더 간다.
    CHECK(scene.IsAt(box, start) && !scene.Simulates(box));
    auto told = world.With<Actor>(actor, [](Actor& value) noexcept { return value.Velocity(); });
    CHECK(told && Near((told.Value() - velocity).Length(), 0.0, VelocityTolerance));

    REQUIRE(world.SetActorMovedByServer(actor, false));
    CHECK(scene.Simulates(box));
    world.SetReceivedVelocity(actor, velocity);
    CHECK(Near(fixture.Kinematics(box).linearVelocity.x, velocity.x, VelocityTolerance));
    fixture.Step(FallSteps);
    const Vec3d now = fixture.ComponentPose(box).translation;
    CHECK(now.x > start.x + 10.0 && now.z < start.z - 10.0);
    // 물리로 움직이는 루트의 속도는 body의 것이다.
    told = world.With<Actor>(actor, [](Actor& value) noexcept { return value.Velocity(); });
    CHECK(told && Near((told.Value() - fixture.Kinematics(box).linearVelocity).Length(), 0.0,
                       VelocityTolerance));
    CHECK(told.Value().z < -10.0);
}

// 물리 결과도 움직인 것으로 적힌다. 받는 동안 붙은 상자는 떼이지 않고, 놓을 때 떼인다.
TEST(PhysicsServerMoved_AttachedBoxStaysAttached) {
    BodyWorldFixture fixture;
    Scene scene(fixture);
    REQUIRE(scene.ready);
    World& world = *fixture.world;
    const ObjectHandle carrier =
        scene.Box(Vec3d(0.0, 0.0, FloatHeight), true, BoxOptions{.simulate = false});
    const ObjectHandle rider = scene.Box(Vec3d(0.0, 0.0, 0.0), true);
    const ObjectHandle local = scene.Box(Vec3d(SideOffset, 0.0, FloatHeight), false);
    REQUIRE(!carrier.IsNull() && !rider.IsNull() && !local.IsNull());
    scene.Place(rider, carrier, Vec3d(RiderOffset, 0.0, 0.0), false);
    CHECK(Apply<PrimitiveComponent>(
        world, rider, [](PrimitiveComponent& value) noexcept { value.SetSimulatePhysics(true); }));
    fixture.Step(FallSteps);
    const Vec3d place(RiderOffset, 0.0, FloatHeight);
    CHECK(fixture.Parent(rider) == carrier && scene.IsAt(rider, place));

    Array<MovedActor> moved(fixture.allocator);
    REQUIRE(world.TrackActorTransform(scene.ActorOf(local), ActorTransformTracking::Own));
    REQUIRE(world.TakeMovedActors(moved));
    fixture.Step(1);
    REQUIRE(world.TakeMovedActors(moved));
    CHECK(moved.Size() == 1 && moved[0].actor == scene.ActorOf(local) && !moved[0].teleported);

    REQUIRE(world.ReleaseReceivedActor(scene.ActorOf(rider)));
    CHECK(fixture.Parent(rider).IsNull() && scene.IsAt(rider, place) && scene.Simulates(rider));
    fixture.Step(FallSteps);
    CHECK(!scene.IsAt(rider, place));
}

// 같은 Actor의 자식은 서버와 같게 합쳐진다. 자식의 설정값을 끄지 않고, 놓으면 합친 채로 함께
// 떨어진다.
TEST(PhysicsServerMoved_OwnChildrenWeldLikeTheServer) {
    BodyWorldFixture fixture;
    Scene scene(fixture);
    REQUIRE(scene.ready);
    World& world = *fixture.world;
    auto actor = world.SpawnActorDeferred<PhysicsTestActor>();
    REQUIRE(actor && world.MarkActorReceived(actor.Value()));
    const ObjectHandle root = scene.Add(actor.Value(), Vec3d(0.0, 0.0, FloatHeight), BoxOptions{});
    const ObjectHandle child = scene.Add(actor.Value(), Vec3d(RiderOffset, 0.0, 0.0),
                                         BoxOptions{.simulate = false, .autoWeld = true});
    REQUIRE(world.With<Actor>(actor.Value(),
                              [&](Actor& value) noexcept { return value.SetRootComponent(root); }));
    REQUIRE(Apply<PrimitiveComponent>(
        world, child, [&](PrimitiveComponent& value) noexcept { CHECK(value.AttachTo(root)); }));
    REQUIRE(world.SetActorMovedByServer(actor.Value(), true));
    REQUIRE(world.FinishSpawning(actor.Value()));
    CHECK(scene.WeldRoot(child) == root && !scene.Simulates(root));
    CHECK(!scene.Simulates(child));
    // 실행 중에 붙여 합치는 시뮬레이션 자식도 설정값이 그대로다.
    const ObjectHandle late = scene.Add(actor.Value(), Vec3d(-RiderOffset, 0.0, FloatHeight), {});
    AttachmentRules rules = AttachmentRules::KeepWorldTransform();
    rules.weldSimulatedBodies = true;
    CHECK(Apply<PrimitiveComponent>(world, late, [&](PrimitiveComponent& value) noexcept {
        CHECK(value.AttachTo(root, rules));
    }));
    CHECK(scene.WeldRoot(late) == root && scene.SetToSimulate(late));

    const double mass = fixture.Kinematics(root).mass;
    REQUIRE(world.ReleaseReceivedActor(actor.Value()));
    CHECK(scene.WeldRoot(child) == root && scene.WeldRoot(late) == root);
    CHECK(scene.Simulates(root) && Near(fixture.Kinematics(root).mass, mass, mass * 1.0e-3));
    fixture.Step(FallSteps);
    const Vec3d now = fixture.ComponentPose(root).translation;
    CHECK(now.z < FloatHeight - 10.0);
    CHECK(Near(fixture.ComponentPose(child).translation.z, now.z, 1.0));
}

// 다른 Actor의 루트는 받은 대로 합치고 푼다. 어느 쪽 body가 늦어도, 다시 만들어도 같다.
TEST(PhysicsServerMoved_ReceivedWeldSurvivesLateBodies) {
    enum class Late : uint8 {
        None,
        Rider,
        Carrier
    };
    for (const Late late : {Late::None, Late::Rider, Late::Carrier}) {
        for (const bool carrierSimulates : {true, false}) {
            BodyWorldFixture fixture;
            Scene scene(fixture);
            REQUIRE(scene.ready);
            BoxOptions carrierOptions{.simulate = carrierSimulates};
            BoxOptions riderOptions;
            if (late == Late::Carrier) {
                carrierOptions.collision = CollisionEnabled::NoCollision;
            } else if (late == Late::Rider) {
                riderOptions.collision = CollisionEnabled::NoCollision;
            }

            const ObjectHandle carrier =
                scene.Box(Vec3d(0.0, 0.0, FloatHeight), true, carrierOptions);
            const ObjectHandle rider = scene.Box(Vec3d(0.0, 0.0, 0.0), true, riderOptions);
            REQUIRE(!carrier.IsNull() && !rider.IsNull());
            scene.Place(rider, carrier, Vec3d(RiderOffset, 0.0, 0.0), true);
            CHECK(scene.WeldRoot(rider) == (late == Late::None ? carrier : ObjectHandle{}));
            CHECK(fixture.Parent(rider) == carrier);
            if (late != Late::None) {
                scene.SetCollision(late == Late::Rider ? rider : carrier,
                                   CollisionEnabled::QueryAndPhysics);
            }

            CHECK(scene.WeldRoot(rider) == carrier && scene.SetToSimulate(rider));
            CHECK(fixture.Body(rider).IsNull());
            // 부모의 body를 지웠다 다시 만든다.
            scene.SetCollision(carrier, CollisionEnabled::NoCollision);
            CHECK(scene.WeldRoot(rider).IsNull() && !fixture.Body(rider).IsNull());
            scene.SetCollision(carrier, CollisionEnabled::QueryAndPhysics);
            CHECK(scene.WeldRoot(rider) == carrier);
            // 자기 body도 그렇다.
            scene.SetCollision(rider, CollisionEnabled::NoCollision);
            CHECK(scene.WeldRoot(rider).IsNull());
            scene.SetCollision(rider, CollisionEnabled::QueryAndPhysics);
            CHECK(scene.WeldRoot(rider) == carrier);

            // 서버가 풀면 푼다. 붙은 채다.
            scene.Place(rider, carrier, Vec3d(RiderOffset, 0.0, 0.0), false);
            CHECK(scene.WeldRoot(rider).IsNull() && !fixture.Body(rider).IsNull());
            CHECK(fixture.Parent(rider) == carrier && !scene.Simulates(rider));
            scene.SetCollision(carrier, CollisionEnabled::NoCollision);
            scene.SetCollision(carrier, CollisionEnabled::QueryAndPhysics);
            CHECK(scene.WeldRoot(rider).IsNull());
        }
    }
}

// 이쪽 설정의 자동 용접이 먼저 합쳐도 서버가 아니라면 풀고, 다시 합치지 않는다.
TEST(PhysicsServerMoved_ServerOverridesAutoWeld) {
    BodyWorldFixture fixture;
    Scene scene(fixture);
    REQUIRE(scene.ready);
    World& world = *fixture.world;
    const ObjectHandle carrier = scene.Box(Vec3d(0.0, 0.0, FloatHeight), true);
    auto actor = world.SpawnActorDeferred<PhysicsTestActor>();
    REQUIRE(!carrier.IsNull() && actor && world.MarkActorReceived(actor.Value()));
    const ObjectHandle rider = scene.Add(actor.Value(), Vec3d(RiderOffset, 0.0, 0.0),
                                         BoxOptions{.simulate = false, .autoWeld = true});
    REQUIRE(Apply<PrimitiveComponent>(
        world, rider, [&](PrimitiveComponent& value) noexcept { CHECK(value.AttachTo(carrier)); }));
    REQUIRE(world.With<Actor>(
        actor.Value(), [&](Actor& value) noexcept { return value.SetRootComponent(rider); }));
    REQUIRE(world.SetActorMovedByServer(actor.Value(), true));
    REQUIRE(world.FinishSpawning(actor.Value()));
    CHECK(scene.WeldRoot(rider) == carrier);
    scene.Place(rider, carrier, Vec3d(RiderOffset, 0.0, 0.0), false);
    CHECK(scene.WeldRoot(rider).IsNull() && !fixture.Body(rider).IsNull());
    const auto recreate = [&](ObjectHandle component) noexcept {
        scene.SetCollision(component, CollisionEnabled::NoCollision);
        scene.SetCollision(component, CollisionEnabled::QueryAndPhysics);
    };
    recreate(rider);
    recreate(carrier);
    CHECK(scene.WeldRoot(rider).IsNull());
    // 놓은 뒤에는 이쪽 설정이 정한다.
    REQUIRE(world.ReleaseReceivedActor(actor.Value()));
    recreate(rider);
    CHECK(scene.WeldRoot(rider) == carrier);
}

// 합칠 body를 기다리는 채로 놓으면 붙은 채 멈춰 기다리고, 떼면 스스로 움직인다.
TEST(PhysicsServerMoved_ReleasedWhileWaitingToWeld) {
    for (const bool detach : {true, false}) {
        BodyWorldFixture fixture;
        Scene scene(fixture);
        REQUIRE(scene.ready);
        World& world = *fixture.world;
        const ObjectHandle carrier =
            scene.Box(Vec3d(0.0, 0.0, FloatHeight), true,
                      BoxOptions{.simulate = false, .collision = CollisionEnabled::NoCollision});
        const ObjectHandle rider = scene.Box(Vec3d(0.0, 0.0, 0.0), true);
        REQUIRE(!carrier.IsNull() && !rider.IsNull());
        scene.Place(rider, carrier, Vec3d(RiderOffset, 0.0, 0.0), true);
        REQUIRE(world.ReleaseReceivedActor(scene.ActorOf(rider)));
        fixture.Step(FallSteps);
        const Vec3d place(RiderOffset, 0.0, FloatHeight);
        CHECK(fixture.Parent(rider) == carrier && scene.IsAt(rider, place));
        CHECK(!scene.Simulates(rider) && scene.SetToSimulate(rider));
        if (detach) {
            CHECK(Apply<PrimitiveComponent>(world, rider, [](PrimitiveComponent& value) noexcept {
                CHECK(value.Detach(AttachmentRule::KeepWorld));
            }));
            CHECK(scene.Simulates(rider));
            fixture.Step(FallSteps);
            CHECK(!scene.IsAt(rider, place));
        } else {
            scene.SetCollision(carrier, CollisionEnabled::QueryAndPhysics);
            CHECK(scene.WeldRoot(rider) == carrier);
            // 놓은 뒤에는 부모가 시뮬레이션하면 합친 채 함께 떨어진다.
            CHECK(Apply<PrimitiveComponent>(world, carrier, [](PrimitiveComponent& value) noexcept {
                value.SetSimulatePhysics(true);
            }));
            REQUIRE(world.ReleaseReceivedActor(scene.ActorOf(carrier)));
            fixture.Step(FallSteps);
            const Vec3d fallen = fixture.ComponentPose(carrier).translation;
            CHECK(fallen.z < FloatHeight - 10.0 && scene.WeldRoot(rider) == carrier);
            CHECK(Near(fixture.ComponentPose(rider).translation.z, fallen.z, 1.0));
        }
    }
}

// 부모에 용접된 채 놓인 Actor의 속도를 받아도 합친 body의 속도는 바뀌지 않는다.
TEST(PhysicsServerMoved_WeldedVelocityBelongsToTheRoot) {
    BodyWorldFixture fixture;
    Scene scene(fixture);
    REQUIRE(scene.ready);
    World& world = *fixture.world;
    const ObjectHandle carrier = scene.Box(Vec3d(0.0, 0.0, FloatHeight), false);
    const ObjectHandle rider = scene.Box(Vec3d(0.0, 0.0, 0.0), true);
    REQUIRE(!carrier.IsNull() && !rider.IsNull());
    scene.Place(rider, carrier, Vec3d(RiderOffset, 0.0, 0.0), true);
    REQUIRE(world.ReleaseReceivedActor(scene.ActorOf(rider)));
    REQUIRE(scene.WeldRoot(rider) == carrier);
    const Vec3d before = fixture.Kinematics(carrier).linearVelocity;
    world.SetReceivedVelocity(scene.ActorOf(rider), Vec3d(500.0, 0.0, 0.0));
    CHECK(Near((fixture.Kinematics(carrier).linearVelocity - before).Length(), 0.0,
               VelocityTolerance));
}

// 배치를 쓰는 동안의 통지에서 놓으면 서버의 용접을 뒤늦게 쓰지 않는다. 놓은 상자는 스스로
// 떨어진다.
TEST(PhysicsServerMoved_ReleasedInsideItsPlacement) {
    BodyWorldFixture fixture;
    Scene scene(fixture);
    REQUIRE(scene.ready);
    World& world = *fixture.world;
    const ObjectHandle carrier =
        scene.Box(Vec3d(0.0, 0.0, FloatHeight), true, BoxOptions{.simulate = false});
    for (const bool simulate : {true, false}) {
        const ObjectHandle rider =
            scene.Box(Vec3d(0.0, 0.0, 0.0), true, BoxOptions{.simulate = simulate});
        REQUIRE(!carrier.IsNull() && !rider.IsNull());
        bool released = false;
        CHECK(Apply<PrimitiveComponent>(world, rider, [&](PrimitiveComponent& value) noexcept {
            CHECK(value.transformUpdated.TryAddLambda([&](WeakObjectRef<SceneComponent>) noexcept {
                if (!released) {
                    released = true;
                    CHECK(world.ReleaseReceivedActor(scene.ActorOf(rider)));
                }
            }));
        }));
        scene.Place(rider, carrier, Vec3d(RiderOffset, 0.0, 0.0), true);
        CHECK(released && scene.WeldRoot(rider).IsNull() && !fixture.Body(rider).IsNull());
        // 시뮬레이션하는 것은 놓이며 떼인다. 아닌 것은 붙은 채다.
        CHECK(fixture.Parent(rider) == (simulate ? ObjectHandle{} : carrier));
        CHECK(scene.Simulates(rider) == simulate);
        // 통지가 배치를 다시 쓰지 않게 구독한 상자를 없앤다.
        REQUIRE(world.DestroyActor(scene.ActorOf(rider)));
        fixture.Step(1);
    }
}

// 순간이동으로 받은 배치는 옮긴 거리를 속도로 바꾸지 않아 앞의 상자를 밀지 않는다. 이어지는 이동은
// 그 속도로 민다.
TEST(PhysicsServerMoved_TeleportsDoNotPushBodies) {
    constexpr double Gap = 0.5;
    constexpr double Travel = 10.0;
    for (const bool teleport : {true, false}) {
        BodyWorldFixture fixture;
        Scene scene(fixture);
        REQUIRE(scene.ready);
        World& world = *fixture.world;
        const ObjectHandle mover =
            scene.Box(Vec3d(0.0, 0.0, FloatHeight), true, BoxOptions{.simulate = false});
        const ObjectHandle crate = scene.Box(Vec3d(2.0 * BoxHalf + Gap, 0.0, FloatHeight), false);
        REQUIRE(!mover.IsNull() && !crate.IsNull());
        CHECK(Apply<PrimitiveComponent>(world, crate, [](PrimitiveComponent& value) noexcept {
            value.SetEnableGravity(false);
        }));
        CHECK(Apply<PrimitiveComponent>(world, mover, [&](PrimitiveComponent& value) noexcept {
            ReceivedPlacement placement;
            placement.transform =
                Transform(Quatd::Identity(), Vec3d(Travel, 0.0, FloatHeight), Vec3d::One());
            placement.teleport = teleport;
            CHECK(value.ApplyReceivedPlacement(placement));
        }));
        fixture.Step(1);
        const double carried = fixture.Kinematics(mover).linearVelocity.x;
        const double pushed = fixture.Kinematics(crate).linearVelocity.x;
        constexpr double Moving = 0.5 * Travel / StepSeconds;
        CHECK(teleport ? Near(carried, 0.0, VelocityTolerance) : carried > Moving);
        CHECK(teleport ? pushed < 0.5 * Moving : pushed > Moving);
    }
}

// 물리 루트를 실행 중에 바꾸면 새 루트가 멈추고 앞 루트는 이쪽이 움직인다.
TEST(PhysicsServerMoved_ChangedRootsSwapMotion) {
    BodyWorldFixture fixture;
    Scene scene(fixture);
    REQUIRE(scene.ready);
    World& world = *fixture.world;
    const ObjectHandle first = scene.Box(Vec3d(0.0, 0.0, FloatHeight), true);
    REQUIRE(!first.IsNull());
    const ObjectHandle actor = scene.ActorOf(first);
    const ObjectHandle second = scene.Add(actor, Vec3d(SideOffset, 0.0, FloatHeight), {});
    CHECK(!scene.Simulates(first) && scene.Simulates(second));
    REQUIRE(world.With<Actor>(
        actor, [&](Actor& value) noexcept { return value.SetRootComponent(second); }));
    CHECK(scene.Simulates(first) && !scene.Simulates(second));
    const Vec3d place = fixture.ComponentPose(second).translation;
    fixture.Step(FallSteps);
    CHECK(scene.IsAt(second, place) && !scene.IsAt(first, Vec3d(0.0, 0.0, FloatHeight)));
}

// 루트이면서 배치도 받는 상자는 까닭 하나만 풀어서는 움직이지 않는다. 어느 것을 먼저 풀어도 같다.
TEST(PhysicsServerMoved_BothReasonsMustEnd) {
    for (const bool rootFirst : {true, false}) {
        BodyWorldFixture fixture;
        Scene scene(fixture);
        REQUIRE(scene.ready);
        World& world = *fixture.world;
        const Vec3d start(0.0, 0.0, FloatHeight);
        const ObjectHandle box = scene.Box(start, true);
        REQUIRE(!box.IsNull());
        const ObjectHandle actor = scene.ActorOf(box);
        REQUIRE(world.SetComponentMovedByServer(box, true));
        const auto end = [&](bool root) noexcept {
            CHECK((root ? world.SetActorMovedByServer(actor, false)
                        : world.SetComponentMovedByServer(box, false)));
        };
        end(rootFirst);
        CHECK(!scene.Simulates(box));
        fixture.Step(FallSteps);
        CHECK(scene.IsAt(box, start));
        end(!rootFirst);
        CHECK(scene.Simulates(box));
        fixture.Step(FallSteps);
        CHECK(!scene.IsAt(box, start));
    }
}

// 시작을 미룬 상자는 body가 없어 부딪히지도 떨어지지도 않는다. 끝내면 그때의 자리에 생긴다.
TEST(PhysicsServerMoved_HeldBoxesHaveNoBody) {
    BodyWorldFixture fixture;
    Scene scene(fixture);
    REQUIRE(scene.ready);
    World& world = *fixture.world;
    auto actor = world.SpawnActorDeferred<PhysicsTestActor>();
    REQUIRE(actor);
    auto added = world.AddComponentDeferred<BoxComponent>(actor.Value());
    REQUIRE(added);
    const ObjectHandle box = added.Value();
    CHECK(Apply<BoxComponent>(world, box, [](BoxComponent& value) noexcept {
        CHECK(value.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf)));
        CHECK(value.SetCollisionEnabled(CollisionEnabled::QueryAndPhysics));
        value.SetSimulatePhysics(true);
    }));
    REQUIRE(world.HoldComponentStart(box));
    REQUIRE(world.FinishSpawning(actor.Value()));
    fixture.Step(FallSteps);
    CHECK(fixture.Body(box).IsNull() && scene.IsAt(box, Vec3d()));
    const Vec3d place(0.0, 0.0, FloatHeight);
    CHECK(Apply<BoxComponent>(world, box, [&](BoxComponent& value) noexcept {
        CHECK(value.SetRelativeLocation(place));
    }));
    fixture.Step(1);
    CHECK(fixture.Body(box).IsNull());
    REQUIRE(world.FinishAddingComponent(box));
    CHECK(!fixture.Body(box).IsNull() && scene.Simulates(box) && scene.IsAt(box, place));
    fixture.Step(FallSteps);
    CHECK(!scene.IsAt(box, place));
}

// 용수철은 서버가 옮기는 다른 Actor의 루트를 끝점으로 옮기지 않는다. 자기 Actor의 자식은 옮긴다.
TEST(PhysicsServerMoved_SpringsLeaveReceivedRidersAlone) {
    for (const bool received : {true, false}) {
        BodyWorldFixture fixture;
        Scene scene(fixture);
        REQUIRE(scene.ready);
        World& world = *fixture.world;
        // 용수철은 부모가 물체일 때만 돈다.
        ObjectHandle carrier;
        ObjectHandle spring;
        REQUIRE((fixture.SpawnAttached<BoxComponent, PhysicsSpringComponent>(
            carrier, spring,
            [](BoxComponent& value) noexcept {
                CHECK(value.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf)));
                CHECK(value.SetRelativeLocation(Vec3d(0.0, 0.0, FloatHeight)));
            },
            [](PhysicsSpringComponent&) noexcept {})));
        const ObjectHandle rider =
            scene.Box(Vec3d(0.0, 0.0, 0.0), received,
                      BoxOptions{.simulate = false, .collision = CollisionEnabled::NoCollision});
        REQUIRE(!rider.IsNull());
        CHECK(Apply<PrimitiveComponent>(world, rider, [&](PrimitiveComponent& value) noexcept {
            ReceivedPlacement placement;
            placement.parent = spring;
            placement.transform = Transform(Quatd::Identity(), Vec3d(3.0, 0.0, 0.0), Vec3d::One());
            CHECK(value.ApplyReceivedPlacement(placement));
        }));
        fixture.Step(3);
        CHECK(scene.IsAt(rider, Vec3d(3.0, 0.0, FloatHeight)) == received);
    }
}

// 배치를 서버에서 받는, 루트가 아닌 상자도 켜 둔 채 부모에 붙어 있고 떨어지지 않는다. 풀면 떼여
// 떨어진다. 루트와는 따로다.
TEST(PhysicsServerMoved_PartsWaitForTheServer) {
    BodyWorldFixture fixture;
    Scene scene(fixture);
    REQUIRE(scene.ready);
    World& world = *fixture.world;
    auto actor = world.SpawnActorDeferred<PhysicsTestActor>();
    REQUIRE(actor && world.MarkActorReceived(actor.Value()));
    const ObjectHandle root =
        scene.Add(actor.Value(), Vec3d(0.0, 0.0, FloatHeight), BoxOptions{.simulate = false});
    const ObjectHandle part = scene.Add(actor.Value(), Vec3d(RiderOffset, 0.0, 0.0), {});
    REQUIRE(world.With<Actor>(actor.Value(),
                              [&](Actor& value) noexcept { return value.SetRootComponent(root); }));
    REQUIRE(Apply<PrimitiveComponent>(
        world, part, [&](PrimitiveComponent& value) noexcept { CHECK(value.AttachTo(root)); }));
    REQUIRE(world.SetComponentMovedByServer(part, true));
    REQUIRE(world.FinishSpawning(actor.Value()));
    fixture.Step(FallSteps);
    const Vec3d place(RiderOffset, 0.0, FloatHeight);
    CHECK(fixture.Parent(part) == root && scene.IsAt(part, place));
    CHECK(!scene.Simulates(part) && scene.SetToSimulate(part));
    scene.Place(part, root, Vec3d(RiderOffset, 0.0, RiderOffset), false);
    fixture.Step(FallSteps);
    CHECK(scene.IsAt(part, place + Vec3d(0.0, 0.0, RiderOffset)));

    REQUIRE(world.SetComponentMovedByServer(part, false));
    CHECK(fixture.Parent(part).IsNull() && scene.Simulates(part));
    fixture.Step(FallSteps);
    CHECK(fixture.ComponentPose(part).translation.z < FloatHeight + RiderOffset - 10.0);
    CHECK(scene.IsAt(root, Vec3d(0.0, 0.0, FloatHeight)));
}

// 자리가 그대로여도 용접하고 푼 것은 추적하는 component에 적힌다. 물리가 옮긴 것도 적힌다.
TEST(PhysicsServerMoved_WeldsAndSimulationMarkTrackedParts) {
    BodyWorldFixture fixture;
    Scene scene(fixture);
    REQUIRE(scene.ready);
    World& world = *fixture.world;
    const ObjectHandle root = scene.Box(Vec3d(0.0, 0.0, FloatHeight), false);
    REQUIRE(!root.IsNull());
    const ObjectHandle part = scene.Add(scene.ActorOf(root), Vec3d(RiderOffset, 0.0, FloatHeight),
                                        BoxOptions{.simulate = false});
    Array<MovedComponent> moved(fixture.allocator);
    const auto marked = [&]() noexcept {
        CHECK(world.TakeMovedComponents(moved));
        return moved.Size() == 1 && moved[0].component == part;
    };
    REQUIRE(Apply<PrimitiveComponent>(world, part, [&](PrimitiveComponent& value) noexcept {
        CHECK(value.AttachTo(root, AttachmentRules::KeepWorldTransform()));
    }));
    const auto weld = [&](bool on) noexcept {
        CHECK(Apply<PrimitiveComponent>(world, part, [&](PrimitiveComponent& value) noexcept {
            if (on) {
                value.WeldTo(root);
            } else {
                value.UnWeldFromParent();
            }
        }));
    };
    for (const ComponentTransformTracking tracking :
         {ComponentTransformTracking::Own, ComponentTransformTracking::State}) {
        const bool sees = tracking == ComponentTransformTracking::Own;
        REQUIRE(world.TrackComponentTransform(part, tracking));
        CHECK(world.TakeMovedComponents(moved));
        weld(true);
        CHECK(scene.WeldRoot(part) == root && marked() == sees);
        weld(false);
        CHECK(scene.WeldRoot(part).IsNull() && marked() == sees);
    }

    // 시뮬레이션을 켜면 떼이고, 그 뒤로 매 스텝 적힌다.
    REQUIRE(world.TrackComponentTransform(part, ComponentTransformTracking::Own));
    CHECK(Apply<PrimitiveComponent>(
        world, part, [](PrimitiveComponent& value) noexcept { value.SetSimulatePhysics(true); }));
    CHECK(marked() && fixture.Parent(part).IsNull());
    for (uint32 round = 0; round < 3; ++round) {
        fixture.Step(1);
        CHECK(marked());
    }
}

} // namespace physics_server_moved_tests_file
