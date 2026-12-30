// Actor 단위 충돌 표지 시험이다(Docs/Design/WorldSettings 3.4.1절 WT5a — UE
// SetActorEnableCollision· GetCollisionEnabled_CheckOwner): 끄면 실효 충돌이 NoCollision(자기 값은
// 그대로)이고 body는 남아 시뮬레이션 중이면 바닥을 지나 떨어진다. 다시 켜면 착지한다. 꺼진 채
// spawn한 Actor도 body가 있다. 질의가 맞히지 않는다. World·컴포넌트 공개 API만 쓴다.
#include "PhysicsBodyFixture.h"

#include <World/Physics/WorldCollision.h>

using namespace rocks;
namespace physics_actor_collision_flag_tests_file {

using namespace physics_test_support;

namespace {

const QueryFilter Visibility = QueryFilter::ByChannel(CollisionChannel::Visibility);
constexpr double ChildHalf = 10.0;
constexpr double ChildOffset = 100.0;
constexpr double TraceTop = 1000.0;
constexpr int FallingSteps = 5;
constexpr double SameVelocity = 1.0e-6; // cm/s

bool StartWorld(BodyWorldFixture& fixture) noexcept {
    return fixture.registered && fixture.world && fixture.world->Initialize() &&
           fixture.world->BeginPlay();
}

ObjectHandle OwnerOf(World& world, ObjectHandle component) noexcept {
    auto owner = world.With<Component>(component,
                                       [](Component& value) noexcept { return value.GetOwner(); });
    return owner ? owner.Value() : ObjectHandle{};
}

bool SetActorCollision(World& world, ObjectHandle actor, bool enable) noexcept {
    return world
        .With<Actor>(
            actor,
            [enable](Actor& value) noexcept { return value.SetActorEnableCollision(enable); })
        .IsOk();
}

CollisionEnabled Effective(World& world, ObjectHandle component) noexcept {
    auto resolved = world.With<PrimitiveComponent>(
        component, [](PrimitiveComponent& value) noexcept { return value.TryResolveCollision(); });
    return resolved ? resolved.Value().collisionEnabled : CollisionEnabled::NoCollision;
}

CollisionEnabled Own(World& world, ObjectHandle component) noexcept {
    auto resolved = world.With<PrimitiveComponent>(
        component, [](PrimitiveComponent& value) noexcept { return value.ResolveOwnCollision(); });
    return resolved ? resolved.Value().collisionEnabled : CollisionEnabled::NoCollision;
}

ObjectHandle SpawnBall(BodyWorldFixture& fixture, double height) noexcept {
    return fixture.SpawnShape<SphereComponent>([height](SphereComponent& sphere) noexcept {
        (void)sphere.SetSphereRadius(static_cast<float>(SphereRadius));
        (void)sphere.SetRelativeLocation(Vec3d(0.0, 0.0, height));
        sphere.SetSimulatePhysics(true);
    });
}

} // namespace

// 쉬는 공의 Actor 충돌을 끄면 body가 그대로인 채 바닥을 지나 떨어지고, 다시 켜면 원래 값이다.
TEST(ActorCollisionFlag_KeepsBodyAndFallsThroughFloor) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    REQUIRE(!fixture.SpawnFloor().IsNull());
    const ObjectHandle ball = SpawnBall(fixture, DropHeight);
    REQUIRE(!ball.IsNull());
    fixture.Step(SettleSteps);
    REQUIRE(Near(fixture.ComponentPose(ball).translation.z, SphereRadius, RestHeightTolerance));
    const PhysicsBodyHandle body = fixture.Body(ball);
    const uint32 bodies = fixture.BodyCount();
    REQUIRE(!body.IsNull());

    const ObjectHandle actor = OwnerOf(world, ball);
    REQUIRE(SetActorCollision(world, actor, false));
    CHECK(Effective(world, ball) == CollisionEnabled::NoCollision);
    CHECK(Own(world, ball) == CollisionEnabled::QueryAndPhysics);
    CHECK(world.IsActorCollisionEnabled(actor) == false);
    // body를 지우지 않는다(UE는 필터만 바꾼다).
    CHECK(fixture.Body(ball) == body);
    CHECK(fixture.BodyCount() == bodies);
    // 같은 값은 아무것도 하지 않는다.
    REQUIRE(SetActorCollision(world, actor, false));
    fixture.Step(FallSteps);
    CHECK(fixture.ComponentPose(ball).translation.z < -SphereRadius);
    CHECK(fixture.Body(ball) == body);

    REQUIRE(SetActorCollision(world, actor, true));
    CHECK(Effective(world, ball) == CollisionEnabled::QueryAndPhysics);
    CHECK(fixture.Body(ball) == body);
}

// 꺼진 채 spawn한 Actor도 body가 있고(UE는 만들지 않는다 — 6.2절), 떨어지는 중에 켜면 바닥에 선다.
TEST(ActorCollisionFlag_SpawnedDisabledCollidesWhenEnabled) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    REQUIRE(!fixture.SpawnFloor().IsNull());
    auto actor = world.SpawnActorDeferred<PhysicsTestActor>();
    REQUIRE(actor);
    auto made = world.AddComponent<SphereComponent>(actor.Value());
    REQUIRE(made);
    const ObjectHandle ball = made.Value();
    REQUIRE(Apply<SphereComponent>(world, ball, [](SphereComponent& sphere) noexcept {
        (void)sphere.SetSphereRadius(static_cast<float>(SphereRadius));
        (void)sphere.SetRelativeLocation(Vec3d(0.0, 0.0, DropHeight));
        sphere.SetSimulatePhysics(true);
    }));
    REQUIRE(SetActorCollision(world, actor.Value(), false));
    REQUIRE(world.FinishSpawning(actor.Value()));
    CHECK(!fixture.Body(ball).IsNull());
    CHECK(Effective(world, ball) == CollisionEnabled::NoCollision);

    fixture.Step(1);
    REQUIRE(fixture.ComponentPose(ball).translation.z > SphereRadius * 2.0);
    REQUIRE(SetActorCollision(world, actor.Value(), true));
    fixture.Step(SettleSteps);
    CHECK(Near(fixture.ComponentPose(ball).translation.z, SphereRadius, RestHeightTolerance));
}

// 질의는 Actor 충돌이 꺼진 바닥을 맞히지 않는다(실효 값 NoCollision).
TEST(ActorCollisionFlag_QueriesSkipDisabledActor) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const ObjectHandle floor = fixture.SpawnFloor();
    REQUIRE(!floor.IsNull());
    const Vec3d start(0.0, 0.0, 100.0);
    const Vec3d end(0.0, 0.0, -100.0);
    REQUIRE(LineTraceTest(world, start, end, Visibility, {}));
    const ObjectHandle actor = OwnerOf(world, floor);
    REQUIRE(SetActorCollision(world, actor, false));
    CHECK(!LineTraceTest(world, start, end, Visibility, {}));
    REQUIRE(SetActorCollision(world, actor, true));
    CHECK(LineTraceTest(world, start, end, Visibility, {}));
}

// DisableComponentsSimulatePhysics(UE와 같다)는 모든 PrimitiveComponent의 시뮬레이션을 끈다.
TEST(ActorCollisionFlag_DisableComponentsSimulatePhysics) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const ObjectHandle ball = SpawnBall(fixture, DropHeight);
    REQUIRE(!ball.IsNull());
    auto simulating = [&]() noexcept {
        return world
            .With<PrimitiveComponent>(
                ball,
                [](PrimitiveComponent& value) noexcept { return value.IsSimulatingPhysics(); })
            .Value();
    };
    REQUIRE(simulating());
    REQUIRE(world.With<Actor>(OwnerOf(world, ball), [](Actor& value) noexcept {
        value.DisableComponentsSimulatePhysics();
    }));
    CHECK(!simulating());
}

// 꺼진 채 spawn한 Actor도 autoWeld 자식이 시뮬레이션 루트 body에 합쳐진다(weld는 body 구조라 자기
// 값으로 판단한다). 꺼진 동안 질의는 루트·weld 부분 모두 맞히지 않고, 켜면 weld 부분을 맞힌다.
TEST(ActorCollisionFlag_SpawnedDisabledStillWelds) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    ObjectHandle root;
    ObjectHandle child;
    const bool spawned = fixture.SpawnAttached<SphereComponent, BoxComponent>(
        root, child,
        [&](SphereComponent& sphere) noexcept {
            (void)sphere.SetSphereRadius(static_cast<float>(SphereRadius));
            sphere.SetSimulatePhysics(true);
            sphere.SetEnableGravity(false);
            CHECK(SetActorCollision(world, sphere.GetOwner(), false));
        },
        [](BoxComponent& box) noexcept {
            (void)box.SetBoxExtent(Vec3d(ChildHalf, ChildHalf, ChildHalf));
            (void)box.SetRelativeLocation(Vec3d(0.0, 0.0, ChildOffset));
            box.SetAutoWeld(true);
        });
    REQUIRE(spawned);
    const ObjectHandle actor = OwnerOf(world, root);
    REQUIRE(!world.IsActorCollisionEnabled(actor));
    CHECK(fixture.Body(child).IsNull());
    CHECK(fixture.BodyCount() == 1u);
    CHECK(Effective(world, child) == CollisionEnabled::NoCollision);
    const Vec3d top(0.0, 0.0, TraceTop);
    const Vec3d bottom(0.0, 0.0, -TraceTop);
    CHECK(!LineTraceTest(world, top, bottom, Visibility, {}));

    REQUIRE(SetActorCollision(world, actor, true));
    CHECK(fixture.Body(child).IsNull());
    CHECK(fixture.BodyCount() == 1u);
    HitResult hit;
    REQUIRE(LineTraceFirst(world, top, bottom, Visibility, {}, hit));
    CHECK(hit.component == child);
    REQUIRE(SetActorCollision(world, actor, false));
    CHECK(!LineTraceTest(world, top, bottom, Visibility, {}));
}

// 떨어지는 공의 Actor 충돌을 끄고 켜도 body 속도가 그대로다(body를 다시 만들지 않는다).
TEST(ActorCollisionFlag_KeepsVelocity) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const ObjectHandle ball = SpawnBall(fixture, DropHeight);
    REQUIRE(!ball.IsNull());
    fixture.Step(FallingSteps);
    auto velocity = [&]() noexcept {
        return world
            .With<PrimitiveComponent>(
                ball,
                [](PrimitiveComponent& value) noexcept { return value.GetPhysicsLinearVelocity(); })
            .Value();
    };
    const Vec3d falling = velocity();
    REQUIRE(falling.z < 0.0);
    const ObjectHandle actor = OwnerOf(world, ball);
    REQUIRE(SetActorCollision(world, actor, false));
    CHECK(Near(velocity().z, falling.z, SameVelocity));
    REQUIRE(SetActorCollision(world, actor, true));
    CHECK(Near(velocity().z, falling.z, SameVelocity));
}

} // namespace physics_actor_collision_flag_tests_file
