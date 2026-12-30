// 충돌이 꺼져도 물리 상태를 만드는 칸 시험이다(Docs/Design/PhysicsModule 9.9.10절 PH9e11 — UE
// bAlwaysCreatePhysicsState): NoCollision이어도 body가 있고 질의가 맞히지 않음, 충돌을 끄고 켜도
// 같은 body, 등록 중 setter가 물리 상태를 바로 맞춤, 기본(거짓)은 NoCollision이면 body 없음.
#include "PhysicsBodyFixture.h"

#include <World/Physics/WorldCollision.h>

namespace rocks::test::physics_always_create_state_tests_file {

using physics_test_support::BodyWorldFixture;
using physics_test_support::SideOffset;

namespace {

constexpr double BoxHalf = 20.0;      // cm
constexpr double TraceReach = 1000.0; // cm(상자 위·아래 ray 끝)

const QueryFilter Visibility = QueryFilter::ByChannel(CollisionChannel::Visibility);

// 모든 채널을 막는 상자를 (x, 0, 0)에 둔다. always면 alwaysCreatePhysicsState를 켠다.
void ConfigureBox(BoxComponent& box, double x, CollisionEnabled enabled, bool always) noexcept {
    (void)box.SetBoxExtent(Vec3d(BoxHalf, BoxHalf, BoxHalf));
    (void)box.SetCollisionObjectType(CollisionChannel::WorldDynamic);
    (void)box.SetCollisionResponseToAllChannels(CollisionResponse::Block);
    (void)box.SetCollisionEnabled(enabled);
    (void)box.SetRelativeLocation(Vec3d(x, 0.0, 0.0));
    box.SetAlwaysCreatePhysicsState(always);
}

// (x, 0) 위에서 아래로 쏜 Visibility ray가 막히는지다.
bool TraceHits(World& world, double x) noexcept {
    return LineTraceTest(world, Vec3d(x, 0.0, TraceReach), Vec3d(x, 0.0, -TraceReach), Visibility,
                         {});
}

Result<void> SetCollision(World& world, ObjectHandle box, CollisionEnabled enabled) noexcept {
    return world.With<BoxComponent>(box, [enabled](BoxComponent& component) noexcept {
        return component.SetCollisionEnabled(enabled);
    });
}

void SetAlways(World& world, ObjectHandle box, bool always) noexcept {
    CHECK(world.With<BoxComponent>(box, [always](BoxComponent& component) noexcept {
        component.SetAlwaysCreatePhysicsState(always);
        CHECK(component.AlwaysCreatesPhysicsState() == always);
        return Result<void>::Success();
    }));
}

} // namespace

// 참이면 NoCollision 상자도 body가 있고 ray는 맞히지 않는다(기본 거짓 상자는 body가 없다). 충돌을
// 켜면 같은 body로 ray가 맞히고, 다시 끄면 같은 body로 맞히지 않는다(UE EnsurePhysicsStateCreated —
// 만들어야 함이 그대로라 다시 만들지 않는다).
TEST(PhysicsBody_AlwaysCreateStateKeepsNoCollisionBody) {
    BodyWorldFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());

    const ObjectHandle always = fixture.SpawnShape<BoxComponent>([](BoxComponent& box) noexcept {
        ConfigureBox(box, 0.0, CollisionEnabled::NoCollision, true);
    });
    const ObjectHandle plain = fixture.SpawnShape<BoxComponent>([](BoxComponent& box) noexcept {
        ConfigureBox(box, SideOffset, CollisionEnabled::NoCollision, false);
    });
    REQUIRE(!always.IsNull() && !plain.IsNull());
    const PhysicsBodyHandle body = fixture.Body(always);
    CHECK(!body.IsNull());
    CHECK(fixture.Body(plain).IsNull());
    CHECK(fixture.BodyCount() == 1u);
    CHECK(!TraceHits(world, 0.0));

    REQUIRE(SetCollision(world, always, CollisionEnabled::QueryAndPhysics));
    CHECK(fixture.Body(always) == body);
    CHECK(TraceHits(world, 0.0));

    REQUIRE(SetCollision(world, always, CollisionEnabled::NoCollision));
    CHECK(fixture.Body(always) == body);
    CHECK(!TraceHits(world, 0.0));
}

// 등록 중 setter는 물리 상태를 바로 맞춘다: NoCollision 상자를 참으로 하면 body가 생기고(ray는
// 맞히지 않는다) 거짓으로 하면 지운다. 충돌이 켜진 상자는 거짓으로 해도 body가 그대로다.
TEST(PhysicsBody_AlwaysCreateStateSetterSyncsBody) {
    BodyWorldFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(fixture.world);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());

    const ObjectHandle quiet = fixture.SpawnShape<BoxComponent>([](BoxComponent& box) noexcept {
        ConfigureBox(box, 0.0, CollisionEnabled::NoCollision, false);
    });
    const ObjectHandle solid = fixture.SpawnShape<BoxComponent>([](BoxComponent& box) noexcept {
        ConfigureBox(box, SideOffset, CollisionEnabled::QueryAndPhysics, true);
    });
    REQUIRE(!quiet.IsNull() && !solid.IsNull());
    CHECK(fixture.Body(quiet).IsNull());
    const PhysicsBodyHandle solidBody = fixture.Body(solid);
    CHECK(!solidBody.IsNull());

    SetAlways(world, quiet, true);
    CHECK(!fixture.Body(quiet).IsNull());
    CHECK(fixture.BodyCount() == 2u);
    CHECK(!TraceHits(world, 0.0));

    SetAlways(world, quiet, false);
    CHECK(fixture.Body(quiet).IsNull());
    CHECK(fixture.BodyCount() == 1u);

    SetAlways(world, solid, false);
    CHECK(fixture.Body(solid) == solidBody);
    CHECK(TraceHits(world, SideOffset));
}

} // namespace rocks::test::physics_always_create_state_tests_file
