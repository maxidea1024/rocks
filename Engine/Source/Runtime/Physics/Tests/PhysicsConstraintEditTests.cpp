#include <Base/Compiler.h>
#include <World/Tests/ComponentEditTestSupport.h>

#include "PhysicsBodyFixture.h"

#include <Collision/ConstraintBreakSettings.generated.h>
#include <Collision/ConstraintDrive.generated.h>
#include <Collision/ConstraintDrives.generated.h>
#include <Collision/ConstraintLimits.generated.h>
#include <Collision/ConstraintMotion.generated.h>
#include <World/Physics/PhysicsConstraintComponent.generated.h>
#include <World/Physics/PhysicsConstraintComponent.h>
#include <World/Physics/PhysicsHandleComponent.generated.h>
#include <World/Physics/PhysicsHandleComponent.h>

// 편집한 구속과 물리 handle 값이 장면에 닿는지 본다(Docs/Design/EngineRuntime 26.9절 — ERD186).
#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;
namespace physics_constraint_edit_tests_file {

using namespace physics_test_support;
using namespace component_edit_test_support;

namespace {

constexpr double HangHeight = 500.0; // cm
constexpr int HoldSteps = 30;
constexpr double HoldTolerance = 3.0; // cm
constexpr double DropMin = 50.0;      // cm
constexpr double WeakStiffness = 10.0;
constexpr double LightDamping = 10.0;

template <class T>
ComponentEditTarget TargetOf(BodyWorldFixture& fixture, ObjectHandle component) noexcept {
    return ComponentEditTarget{fixture.world.Get(), &fixture.types, &fixture.allocator, component,
                               GeneratedType<T>::Id()};
}

ObjectHandle SpawnBall(BodyWorldFixture& fixture) noexcept {
    const ObjectHandle ball =
        fixture.SpawnShape<SphereComponent>([](SphereComponent& value) noexcept {
            (void)value.SetSphereRadius(static_cast<float>(SphereRadius));
            (void)value.SetRelativeLocation(Vec3d(0.0, 0.0, HangHeight));
            value.SetSimulatePhysics(true);
        });
    World& world = *fixture.world;
    auto owner =
        world.With<Component>(ball, [](Component& value) noexcept { return value.GetOwner(); });
    const bool rooted = owner && world.With<Actor>(owner.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(ball);
    });
    return rooted ? ball : ObjectHandle{};
}

double Height(BodyWorldFixture& fixture, ObjectHandle component) noexcept {
    return fixture.ComponentPose(component).translation.z;
}

} // namespace

// 편집은 묶음 뒤 새 값으로 다시 묶고, 실행 중 API는 묶인 채 값만 바꾼다. 끊긴 구속은 그대로다.
TEST(PhysicsConstraintEdit_RebindsAfterTheFlush) {
    BodyWorldFixture fixture;
    REQUIRE(fixture.registered && fixture.world->Initialize() && fixture.world->BeginPlay());
    World& world = *fixture.world;
    const ObjectHandle ball = SpawnBall(fixture);
    REQUIRE(!ball.IsNull());
    auto owner =
        world.With<Component>(ball, [](Component& value) noexcept { return value.GetOwner(); });
    REQUIRE(owner);
    const ObjectHandle constraint = fixture.SpawnShape<PhysicsConstraintComponent>(
        [&](PhysicsConstraintComponent& value) noexcept {
            (void)value.SetRelativeLocation(Vec3d(0.0, 0.0, HangHeight));
            value.SetConstraintActor1(WeakObjectRef<Actor>(owner.Value()));
        });
    REQUIRE(!constraint.IsNull());
    ComponentEditTarget target = TargetOf<PhysicsConstraintComponent>(fixture, constraint);
    const auto handle = [](const PhysicsConstraintComponent& value) noexcept {
        return value.ConstraintHandle();
    };
    const auto first = target.Of<PhysicsConstraintComponent>(handle);
    REQUIRE(!first.IsNull());
    fixture.Step(HoldSteps);
    CHECK(math::Abs(Height(fixture, ball) - HangHeight) < HoldTolerance);

    EditRecorder recorder(target);
    REQUIRE(target.EditEnum("constraintLimits.linearZ", ConstraintMotion::Free));
    CHECK(target.Of<PhysicsConstraintComponent>(handle) == first);
    world.FlushDeferredEditEffects();
    const auto second = target.Of<PhysicsConstraintComponent>(handle);
    CHECK(!second.IsNull() && !(second == first));
    REQUIRE(world.With<PrimitiveComponent>(
        ball, [](PrimitiveComponent& value) noexcept { value.WakeRigidBody(); }));
    fixture.Step(HoldSteps);
    CHECK(Height(fixture, ball) < HangHeight - DropMin);

    // undo는 지금 자리에 다시 묶는다.
    REQUIRE(recorder.ready && recorder.Undo());
    world.FlushDeferredEditEffects();
    fixture.Step(1);
    const double held = Height(fixture, ball);
    fixture.Step(HoldSteps);
    CHECK(math::Abs(Height(fixture, ball) - held) < HoldTolerance);

    const auto third = target.Of<PhysicsConstraintComponent>(handle);
    CHECK(target.Of<PhysicsConstraintComponent>([](PhysicsConstraintComponent& value) noexcept {
        return value.SetLinearYLimit(ConstraintMotion::Limited, 5.0).IsOk();
    }));
    world.FlushDeferredEditEffects();
    CHECK(target.Of<PhysicsConstraintComponent>(handle) == third);

    REQUIRE(world.With<PhysicsConstraintComponent>(
        constraint, [](PhysicsConstraintComponent& value) noexcept { value.BreakConstraint(); }));
    REQUIRE(target.Edit("disableCollision", true));
    world.FlushDeferredEditEffects();
    CHECK(target.Of<PhysicsConstraintComponent>(handle).IsNull());
}

// 잡고 있는 body가 편집한 drive를 곧 따른다.
TEST(PhysicsHandleEdit_DriveReachesTheGrabbedBody) {
    BodyWorldFixture fixture;
    REQUIRE(fixture.registered && fixture.world->Initialize() && fixture.world->BeginPlay());
    World& world = *fixture.world;
    const ObjectHandle ball = SpawnBall(fixture);
    const ObjectHandle holder =
        fixture.SpawnShape<PhysicsHandleComponent>([](PhysicsHandleComponent&) noexcept {});
    REQUIRE(!ball.IsNull() && !holder.IsNull());
    REQUIRE(world.With<PhysicsHandleComponent>(holder, [&](PhysicsHandleComponent& value) noexcept {
        // 기본 감쇠(200)로는 약한 스프링에서도 거의 내려가지 않는다.
        return value.SetLinearDamping(LightDamping).IsOk() &&
               value.GrabComponentAtLocation(ball, Name(), Vec3d(0.0, 0.0, HangHeight));
    }));
    fixture.Step(HoldSteps);
    CHECK(math::Abs(Height(fixture, ball) - HangHeight) < HoldTolerance);

    ComponentEditTarget target = TargetOf<PhysicsHandleComponent>(fixture, holder);
    using Handle = PhysicsHandleComponent;
    EditRecorder recorder(target);
    // drive 값은 잠든 body를 깨우지 않는다.
    const auto wake = [&]() noexcept {
        return world
            .With<PrimitiveComponent>(
                ball, [](PrimitiveComponent& value) noexcept { value.WakeRigidBody(); })
            .IsOk();
    };
    REQUIRE(target.Edit("linearStiffness", WeakStiffness) && wake());
    fixture.Step(HoldSteps);
    CHECK(Height(fixture, ball) < HangHeight - DropMin / 2.0);
    REQUIRE(recorder.ready && recorder.Undo() && wake());
    fixture.Step(HoldSteps * 2);
    CHECK(math::Abs(Height(fixture, ball) - HangHeight) < HoldTolerance);
    CHECK(Settles<Handle>(target, "angularDamping", -3.0, 0.0,
                          [](const Handle& value) noexcept { return value.AngularDamping(); }));
}

} // namespace physics_constraint_edit_tests_file
#endif
