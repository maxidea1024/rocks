// WorldSettings 중력 시험이다(Docs/Design/WorldSettings 3.4.3절 WT5b — UE
// AWorldSettings::GetGravityZ· 장면 중력): Jolt 장면은 접점을 꽂을 때 World 중력을 받고, override가
// 바뀌면 다음 step부터 새 중력으로 떨어진다. 필드 쓰기는 다음 Tick에 들어온다. 잠든 body는 깨우지
// 않는다. World·컴포넌트 공개 API만 쓴다.
#include "PhysicsBodyFixture.h"

#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

using namespace rocks;
namespace physics_world_gravity_tests_file {

using namespace physics_test_support;

namespace {

constexpr double HalfGravityZ = GravityZ * 0.5;
constexpr double UpwardGravityZ = -GravityZ;
constexpr double HighDrop = 5000.0;
// 감쇠(기본 선형 감쇠)를 견디는 속도 비교의 상대 허용 오차다.
constexpr double VelocityShare = 0.02;
constexpr double SamePosition = 1.0e-6; // cm

bool StartWorld(BodyWorldFixture& fixture) noexcept {
    return fixture.registered && fixture.world && fixture.world->Initialize() &&
           fixture.world->BeginPlay();
}

ObjectHandle SpawnBall(BodyWorldFixture& fixture, double height) noexcept {
    return fixture.SpawnShape<SphereComponent>([height](SphereComponent& sphere) noexcept {
        (void)sphere.SetSphereRadius(static_cast<float>(SphereRadius));
        (void)sphere.SetRelativeLocation(Vec3d(0.0, 0.0, height));
        sphere.SetSimulatePhysics(true);
    });
}

bool SetGravityOverride(World& world, bool enable, double gravityZ) noexcept {
    return world
        .WithWorldSettings<WorldSettings>([enable, gravityZ](WorldSettings& settings) noexcept {
            settings.overrideWorldGravity = enable;
            settings.globalGravityZ = gravityZ;
        })
        .IsOk();
}

double VelocityZ(World& world, ObjectHandle ball) noexcept {
    auto velocity = world.With<PrimitiveComponent>(ball, [](PrimitiveComponent& value) noexcept {
        return value.GetPhysicsLinearVelocity().z;
    });
    return velocity ? velocity.Value() : 0.0;
}

} // namespace

// 접점을 꽂으면 장면이 World 중력(프로젝트 기본)을 받는다. override를 바꾸면 다음 step부터 그
// 중력으로 속도가 붙는다. Tick 중이 아닐 때 쓴 필드는 다음 Tick 시작에 들어온다.
TEST(WorldSettingsValues_JoltSceneUsesGravityNextStep) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    PhysicsScene* scene = world.GetPhysicsScene();
    REQUIRE(scene != nullptr);
    CHECK(world.GravityZ() == GravityZ);
    CHECK(scene->DefaultGravityZ() == GravityZ);
    CHECK(scene->GravityZ() == GravityZ);
    const ObjectHandle ball = SpawnBall(fixture, HighDrop);
    REQUIRE(!ball.IsNull());
    fixture.Step(1);

    REQUIRE(SetGravityOverride(world, true, HalfGravityZ));
    world.RefreshWorldSettingsValues();
    CHECK(world.GravityZ() == HalfGravityZ);
    CHECK(scene->GravityZ() == HalfGravityZ);
    CHECK(scene->DefaultGravityZ() == GravityZ);
    const double before = VelocityZ(world, ball);
    fixture.Step(FallSteps);
    const double gained = VelocityZ(world, ball) - before;
    const double expected = HalfGravityZ * StepSeconds * FallSteps;
    CHECK(Near(gained, expected, math::Abs(expected) * VelocityShare));

    // 필드만 쓰면 다음 Tick 시작까지 그대로다.
    REQUIRE(SetGravityOverride(world, false, HalfGravityZ));
    CHECK(world.GravityZ() == HalfGravityZ);
    CHECK(scene->GravityZ() == HalfGravityZ);
    fixture.Step(1);
    CHECK(world.GravityZ() == GravityZ);
    CHECK(scene->GravityZ() == GravityZ);
}

// 중력을 바꿔도 잠든 body는 그대로 잠들어 있다(UE Chaos·Jolt SetGravity와 같다). 깨우면 새 중력을
// 따른다.
TEST(WorldSettingsValues_SleepingBodyStaysAsleep) {
    BodyWorldFixture fixture;
    REQUIRE(StartWorld(fixture));
    World& world = *fixture.world;
    const ObjectHandle ball = SpawnBall(fixture, HighDrop);
    REQUIRE(!ball.IsNull());
    fixture.Step(1);
    REQUIRE(Apply<PrimitiveComponent>(
        world, ball, [](PrimitiveComponent& value) noexcept { value.PutRigidBodyToSleep(); }));
    auto awake = [&]() noexcept {
        auto read = world.With<PrimitiveComponent>(
            ball, [](PrimitiveComponent& value) noexcept { return value.RigidBodyIsAwake(); });
        return read && read.Value();
    };
    REQUIRE(!awake());
    const double asleepZ = fixture.ComponentPose(ball).translation.z;

    REQUIRE(SetGravityOverride(world, true, UpwardGravityZ));
    world.RefreshWorldSettingsValues();
    fixture.Step(FallSteps);
    CHECK(!awake());
    CHECK(Near(fixture.ComponentPose(ball).translation.z, asleepZ, SamePosition));

    REQUIRE(Apply<PrimitiveComponent>(
        world, ball, [](PrimitiveComponent& value) noexcept { value.WakeRigidBody(); }));
    fixture.Step(FallSteps);
    CHECK(fixture.ComponentPose(ball).translation.z > asleepZ);
}

} // namespace physics_world_gravity_tests_file
