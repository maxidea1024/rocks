#include <Base/Compiler.h>
#include <World/Tests/ComponentEditTestSupport.h>

#include "PhysicsBodyFixture.h"

// 편집한 물리 값이 body에 닿는지 본다(Docs/Design/EngineRuntime 24.3.10절 — ERD184): 편집·undo는
// 미룬 효과로 body를 다시 만들고, 실행 중 API는 body를 그대로 두고 값만 바꾼다.
#if ROCKS_WITH_EDITOR_DATA
using namespace rocks;
namespace physics_body_edit_tests_file {

using namespace physics_test_support;
using namespace component_edit_test_support;

namespace {

constexpr float EditedMass = 25.0f;
constexpr double MassTolerance = 0.01; // kg

ComponentEditTarget TargetOf(BodyWorldFixture& fixture, ObjectHandle component) noexcept {
    return ComponentEditTarget{fixture.world.Get(), &fixture.types, &fixture.allocator, component,
                               GeneratedType<SphereComponent>::Id()};
}

ObjectHandle SpawnBall(BodyWorldFixture& fixture) noexcept {
    return fixture.SpawnShape<SphereComponent>([](SphereComponent& ball) noexcept {
        (void)ball.SetSphereRadius(static_cast<float>(SphereRadius));
        ball.SetSimulatePhysics(true);
    });
}

} // namespace

// 한 묶음의 여러 편집은 body를 한 번만 다시 만든다. undo도 body에 닿는다.
TEST(PhysicsBodyEdit_RebuildsTheBodyOncePerFlush) {
    BodyWorldFixture fixture;
    REQUIRE(fixture.registered && fixture.world->Initialize() && fixture.world->BeginPlay());
    const ObjectHandle ball = SpawnBall(fixture);
    const PhysicsBodyHandle first = fixture.Body(ball);
    REQUIRE(!first.IsNull());
    const double initial = fixture.Kinematics(ball).mass;

    ComponentEditTarget target = TargetOf(fixture, ball);
    EditRecorder recorder(target);
    REQUIRE(target.Edit("bodySettings.overrideMass", true));
    REQUIRE(target.Edit("bodySettings.massInKgOverride", EditedMass));
    // 묶음이 끝날 때까지 옛 body다.
    CHECK(fixture.Body(ball) == first);
    const uint32 bodies = fixture.BodyCount();
    fixture.world->FlushDeferredEditEffects();
    const PhysicsBodyHandle second = fixture.Body(ball);
    CHECK(!second.IsNull() && !(second == first) && fixture.BodyCount() == bodies);
    CHECK(Near(fixture.Kinematics(ball).mass, EditedMass, MassTolerance));

    REQUIRE(target.Edit("bodySettings.overrideMass", false));
    fixture.world->FlushDeferredEditEffects();
    CHECK(Near(fixture.Kinematics(ball).mass, initial, MassTolerance));
    REQUIRE(recorder.ready && recorder.Undo());
    fixture.world->FlushDeferredEditEffects();
    CHECK(Near(fixture.Kinematics(ball).mass, EditedMass, MassTolerance));
}

// 실행 중 크기 바꾸기는 body를 두고 형상만 바꾼다. 같은 필드의 편집은 다시 만든다.
TEST(PhysicsBodyEdit_RuntimeApiKeepsTheBody) {
    BodyWorldFixture fixture;
    REQUIRE(fixture.registered && fixture.world->Initialize() && fixture.world->BeginPlay());
    const ObjectHandle ball = SpawnBall(fixture);
    const PhysicsBodyHandle first = fixture.Body(ball);
    REQUIRE(!first.IsNull());
    REQUIRE(fixture.world->With<SphereComponent>(ball, [](SphereComponent& sphere) noexcept {
        sphere.SetGenerateOverlapEvents(!sphere.GeneratesOverlapEvents());
        return sphere.SetSphereRadius(static_cast<float>(SphereRadius * 2.0));
    }));
    fixture.world->FlushDeferredEditEffects();
    CHECK(fixture.Body(ball) == first);

    ComponentEditTarget target = TargetOf(fixture, ball);
    REQUIRE(target.Edit("sphereRadius", static_cast<float>(SphereRadius)));
    fixture.world->FlushDeferredEditEffects();
    CHECK(!fixture.Body(ball).IsNull() && !(fixture.Body(ball) == first));
}

} // namespace physics_body_edit_tests_file
#endif
