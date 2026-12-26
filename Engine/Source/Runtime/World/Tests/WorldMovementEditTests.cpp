#include <Base/Compiler.h>
#include <TestSupport/Test.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/MovementComponent.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.h>
#include <World/Movement/PathMoverComponent.generated.h>
#include <World/Movement/PathMoverComponent.h>
#include <World/Movement/ProjectileMovementComponent.generated.h>
#include <World/Movement/ProjectileMovementComponent.h>
#include <World/Movement/RotatingMovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.h>
#include <World/Physics/PhysicsConstraintComponent.generated.h>
#include <World/Physics/PhysicsConstraintComponent.h>
#include <World/Physics/PhysicsHandleComponent.generated.h>
#include <World/Physics/PhysicsHandleComponent.h>
#include <World/Physics/PhysicsSpringComponent.generated.h>
#include <World/Physics/PhysicsSpringComponent.h>
#include <World/Physics/PhysicsThrusterComponent.generated.h>
#include <World/Physics/PhysicsThrusterComponent.h>
#include <World/Physics/RadialForceComponent.generated.h>
#include <World/Physics/RadialForceComponent.h>
#include <World/Tests/ComponentEditRig.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <World/World.h>

// 이동과 물리 보조 필드 편집 시험이다(Docs/Design/EngineRuntime 26.9절 — CR8, ERD186): 필드마다
// setter, 범위 맞춤, 평면 축과 법선, 움직이는 동안 편집한 경로 점.
#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;
namespace world_movement_edit_tests_file {

using namespace component_edit_test_support;

namespace {

// 이동과 힘은 Tick이 값을 읽어 Apply가 없다.
constexpr const char* FieldsWithoutApply[] = {"velocity_",
                                              "constrainToPlane_",
                                              "planeConstraintNormal_",
                                              "planeConstraintOrigin_",
                                              "planeConstraintAxis_",
                                              "snapToPlaneAtStart_",
                                              "autoRegisterUpdatedComponent_",
                                              "autoUpdateTickRegistration_",
                                              "tickBeforeOwner_",
                                              "autoRegisterPhysicsVolumeUpdates_",
                                              "componentShouldUpdatePhysicsVolume_",
                                              "navMovementProperties_",
                                              "navAgentProperties_",
                                              "duration_",
                                              "behaviour_",
                                              "pauseOnImpact_",
                                              "sweep_",
                                              "teleportType_",
                                              "checkIfStillInWorld_",
                                              "forceSubStepping_",
                                              "maxSimulationTimeStep_",
                                              "maxSimulationIterations_",
                                              "initialSpeed_",
                                              "maxSpeed_",
                                              "rotationFollowsVelocity_",
                                              "rotationRemainsVertical_",
                                              "initialVelocityInLocalSpace_",
                                              "simulationEnabled_",
                                              "simulationUseScopedMovement_",
                                              "projectileGravityScale_",
                                              "homing_",
                                              "homingAccelerationMagnitude_",
                                              "shouldBounce_",
                                              "bounciness_",
                                              "friction_",
                                              "bounceVelocityStopSimulatingThreshold_",
                                              "minFrictionFraction_",
                                              "bounceAngleAffectsFriction_",
                                              "sweepCollision_",
                                              "bounceAdditionalIterations_",
                                              "rotationRate_",
                                              "pivotTranslation_",
                                              "rotationInLocalSpace_",
                                              "interpolateTarget_",
                                              "interpolationSpeed_",
                                              "springStiffness_",
                                              "springDamping_",
                                              "springLengthAtRest_",
                                              "springRadius_",
                                              "springChannel_",
                                              "ignoreSelf_",
                                              "thrustStrength_",
                                              "radius_",
                                              "falloff_",
                                              "impulseStrength_",
                                              "impulseVelocityChange_",
                                              "ignoreOwningActor_",
                                              "forceStrength_",
                                              "objectTypesToAffect_"};

constexpr double PathTolerance = 1.0e-3; // cm
constexpr double TickSeconds = 0.1;

} // namespace

TEST(MovementEdit_EveryEditFieldHasASetter) {
    ComponentEditRig rig;
    REQUIRE(rig.ready);
    CHECK(BrokenEditFields<NavMovementComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<PathMoverComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<ProjectileMovementComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<RotatingMovementComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<PhysicsConstraintComponent>(rig) == 0);
    CHECK(BrokenEditFields<PhysicsHandleComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<PhysicsSpringComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<PhysicsThrusterComponent>(rig, FieldsWithoutApply) == 0);
    CHECK(BrokenEditFields<RadialForceComponent>(rig, FieldsWithoutApply) == 0);
}

TEST(MovementEdit_PlaneAxisAndNormalFollowEachOther) {
    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<RotatingMovementComponent>());
    using Movement = MovementComponent;
    const auto axis = [](const Movement& movement) noexcept {
        return movement.PlaneConstraintAxisSetting();
    };
    const auto normal = [](const Movement& movement) noexcept {
        return movement.PlaneConstraintNormal();
    };
    EditRecorder recorder(rig);
    REQUIRE(rig.EditEnum("planeConstraintAxis", PlaneConstraintAxis::Y));
    CHECK(recorder.ready && recorder.count == 2);

    // 법선을 편집하면 축은 Custom이 되고, 축이 두었던 법선에서 이어진다.
    REQUIRE(rig.Edit("planeConstraintNormal.y", 3.0));
    CHECK(rig.Of<Movement>(axis) == PlaneConstraintAxis::Custom);
    CHECK(rig.Of<Movement>(normal) == Vec3d(0.0, 1.0, 0.0));
    REQUIRE(recorder.Undo());
    CHECK(rig.Of<Movement>(axis) == PlaneConstraintAxis::Y);
}

TEST(MovementEdit_ClampsToTheUnrealRange) {
    {
        ComponentEditRig rig;
        REQUIRE(rig.ready && rig.Add<ProjectileMovementComponent>());
        using Projectile = ProjectileMovementComponent;
        CHECK(Settles<Projectile>(rig, "initialSpeed", -5.0, 0.0,
                                  [](const Projectile& p) noexcept { return p.InitialSpeed(); }));
        CHECK(Settles<Projectile>(
            rig, "minFrictionFraction", 4.0, 1.0,
            [](const Projectile& p) noexcept { return p.MinFrictionFraction(); }));
        CHECK(Settles<Projectile>(
            rig, "maxSimulationIterations", 0, 1,
            [](const Projectile& p) noexcept { return p.MaxSimulationIterations(); }));
    }

    {
        ComponentEditRig rig;
        REQUIRE(rig.ready && rig.Add<PathMoverComponent>());
        using Path = PathMoverComponent;
        CHECK(Settles<Path>(rig, "duration", 0.0f, Path::MinDuration,
                            [](const Path& path) noexcept { return path.Duration(); }));
    }

    {
        ComponentEditRig rig;
        REQUIRE(rig.ready && rig.Add<PhysicsSpringComponent>());
        using Spring = PhysicsSpringComponent;
        CHECK(Settles<Spring>(rig, "springRadius", -1.0f, Spring::MinSpringLength,
                              [](const Spring& spring) noexcept { return spring.SpringRadius(); }));
    }

    ComponentEditRig rig;
    REQUIRE(rig.ready && rig.Add<PhysicsConstraintComponent>());
    REQUIRE(rig.Edit("constraintLimits.linearLimit", -5.0));
    REQUIRE(rig.Edit("constraintLimits.twistLimitDegrees", 900.0));
    REQUIRE(rig.Edit("constraintBreak.linearThreshold", -1.0));
    CHECK(rig.Of<PhysicsConstraintComponent>([](PhysicsConstraintComponent& constraint) noexcept {
        const ConstraintLimits& limits = constraint.Limits();
        // 실행 중 setter가 받는 값이다.
        return limits.linearLimit == 0.0 && limits.twistLimitDegrees < 900.0 &&
               constraint.SetConstraintLimits(limits) &&
               constraint.BreakSettings().linearThreshold == 0.0;
    }));
}

TEST(MovementEdit_PathFollowsEditedPoints) {
    ComponentEditRig rig(WorldKind::Game);
    REQUIRE(rig.ready);
    World& world = *rig.world;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto root = world.AddComponent<SceneComponent>(actor.Value());
    auto mover = world.AddComponent<PathMoverComponent>(actor.Value());
    REQUIRE(root && mover);
    REQUIRE(world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
        return value.SetRootComponent(root.Value());
    }));
    REQUIRE(world.With<PathMoverComponent>(mover.Value(), [](PathMoverComponent& path) noexcept {
        CHECK(path.AddControlPoint(Vec3d(), true));
        CHECK(path.AddControlPoint(Vec3d(100.0, 0.0, 0.0), true));
        return path.AddControlPoint(Vec3d(200.0, 0.0, 0.0), true);
    }));
    rig.component = mover.Value();
    rig.type = GeneratedType<PathMoverComponent>::Id();
    REQUIRE(world.BeginPlay());
    const auto location = [&]() noexcept {
        auto read = world.With<SceneComponent>(
            root.Value(), [](SceneComponent& scene) noexcept { return scene.WorldLocation().x; });
        return read ? read.Value() : -1.0;
    };
    for (int tick = 0; tick < 5; ++tick) {
        REQUIRE(world.Tick(TickSeconds));
    }

    CHECK(math::Abs(location() - 100.0) < PathTolerance);

    // 마지막 구간이 세 배로 길어지면 시간 몫도 다시 나눈다: 0.6초는 전체 400 cm의 240 cm다.
    REQUIRE(rig.Edit("controlPoints[2].position.x", 400.0));
    REQUIRE(world.Tick(TickSeconds));
    CHECK(math::Abs(location() - 240.0) < PathTolerance);
}

} // namespace world_movement_edit_tests_file
#endif
