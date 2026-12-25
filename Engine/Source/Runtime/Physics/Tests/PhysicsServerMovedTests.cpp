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
    const ObjectHandle carrier = scene.Box(Vec3d(0.0, 0.0, FloatHeight), true);
    const ObjectHandle rider =
        scene.Box(Vec3d(0.0, 0.0, 0.0), true, BoxOptions{.simulate = false, .autoWeld = true});
    REQUIRE(!carrier.IsNull() && !rider.IsNull());
    scene.Place(rider, carrier, Vec3d(RiderOffset, 0.0, 0.0), false);
    CHECK(scene.WeldRoot(rider).IsNull());
    const auto recreate = [&](ObjectHandle component) noexcept {
        scene.SetCollision(component, CollisionEnabled::NoCollision);
        scene.SetCollision(component, CollisionEnabled::QueryAndPhysics);
    };
    recreate(rider);
    recreate(carrier);
    CHECK(scene.WeldRoot(rider).IsNull());
    // 놓은 뒤에는 이쪽 설정이 정한다.
    REQUIRE(fixture.world->ReleaseReceivedActor(scene.ActorOf(rider)));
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
        }
    }
}

// 용수철은 서버가 옮기는 다른 Actor의 루트를 끝점으로 옮기지 않는다. 자기 Actor의 자식은 옮긴다.
TEST(PhysicsServerMoved_SpringsLeaveReceivedRidersAlone) {
    for (const bool received : {true, false}) {
        BodyWorldFixture fixture;
        Scene scene(fixture);
        REQUIRE(scene.ready);
        World& world = *fixture.world;
        const auto spring =
            fixture.SpawnShape<PhysicsSpringComponent>([](PhysicsSpringComponent& value) noexcept {
                CHECK(value.SetRelativeLocation(Vec3d(0.0, 0.0, FloatHeight)));
            });
        const ObjectHandle rider =
            scene.Box(Vec3d(0.0, 0.0, 0.0), received, BoxOptions{.simulate = false});
        REQUIRE(!spring.IsNull() && !rider.IsNull());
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

} // namespace physics_server_moved_tests_file
