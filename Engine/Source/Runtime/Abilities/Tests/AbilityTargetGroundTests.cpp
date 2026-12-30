#include "AbilityAimTestSupport.h"

#include <Abilities/TargetGroundActor.generated.h>
#include <Abilities/TargetGroundActor.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

// 바닥을 고르는 조준이다(Docs/Design/Abilities 7.4절).
namespace rocks::test {

namespace ability_target_ground_tests_file {

namespace {

using ability_test::Ahead;
using ability_test::FloorTop;
using ability_test::Range;
using ability_test::TargetScene;

constexpr double Radius = 50.0;
constexpr double SweepTolerance = 0.5; // cm
// 벽에서 떨어져 내려가는 거리다.
constexpr double Gap = 1.0;
constexpr Vec3d WallHalf(10.0, 200.0, 100.0);

struct GroundScene : TargetScene {
    GroundScene() noexcept {
        (void)EmbodyBox();
    }

    template <class Edit>
    ErrorCode Ground(const Edit& edit) noexcept {
        return TraceWith<TargetGroundActor>(edit);
    }

    // 고른 것이 바닥 actor의 x가 (low, high]인 자리인지다.
    bool Stands(ObjectHandle actor, double low, double high) const noexcept {
        const HitResult* const hit = ChosenHit();
        return hit != nullptr && hit->actor == actor && hit->blockingHit && hit->location.x > low &&
               hit->location.x <= high && math::IsNearlyZero(hit->location.y, SweepTolerance) &&
               math::IsNearlyZero(hit->location.z - FloorTop, SweepTolerance);
    }
};

} // namespace

TEST(TargetGroundActor_PicksTheFloorBelowTheAim) {
    GroundScene scene;
    const auto same = [](TargetGroundActor&) noexcept {};
    // 바닥이 없으면 고르지 못한다.
    REQUIRE(scene.Ground(same) == ErrorCode::None);
    CHECK(scene.Noted("cancelled"));
    const ObjectHandle floor = scene.Floor();
    REQUIRE(scene.Ground(same) == ErrorCode::None);
    CHECK(scene.Noted("chosen") && scene.HitNear(Vec3d(Range - Gap, 0.0, FloorTop)));
    CHECK(scene.ChosenHit()->actor == floor && scene.ChosenHit()->traceStart == Vec3d());
    // 벽을 겨누면 벽 앞의 바닥이다.
    (void)scene.Blocker(Ahead, WallHalf);
    REQUIRE(scene.Ground(same) == ErrorCode::None);
    CHECK(scene.HitNear(Vec3d(Ahead.x - WallHalf.x - Gap, 0.0, FloorTop)));
    CHECK(scene.ChosenHit() != nullptr && scene.ChosenHit()->actor == floor);
}

// 구로 겨누는 몸이 벽에 붙어 있으면 벽 앞의 바닥이다. 벽 뒤로 가지 않는다.
TEST(TargetGroundActor_StaysBeforeATouchingWall) {
    GroundScene scene;
    const ObjectHandle floor = scene.Floor();
    (void)scene.Blocker(Vec3d(30.0, 0.0, 0.0), WallHalf);
    REQUIRE(scene.Ground([](TargetGroundActor& actor) noexcept { actor.radius = Radius; }) ==
            ErrorCode::None);
    CHECK(scene.Stands(floor, -Gap - SweepTolerance, 0.0));
}

// 위에서 Pawn을 겨누면 그 발밑이다.
TEST(TargetGroundActor_LooksThroughPawns) {
    GroundScene scene;
    const ObjectHandle floor = scene.Floor();
    const ObjectHandle pawn = scene.SpawnPawn(Ahead);
    const ObjectHandle lookout = scene.Lookout(Ahead + Vec3d(0.0, 0.0, 400.0), Ahead);
    PrimitiveComponent& capsule =
        scene.world.Get<PrimitiveComponent>(scene.world.Get<Actor>(pawn).RootComponent());
    for (const CollisionResponse response : {CollisionResponse::Ignore, CollisionResponse::Block}) {
        REQUIRE(capsule.SetCollisionResponseToChannel(CollisionChannel::Visibility, response));
        REQUIRE(scene.Ground([&](TargetGroundActor& actor) noexcept {
            actor.source.object = lookout;
        }) == ErrorCode::None);
        REQUIRE(scene.ChosenHit() != nullptr);
        CHECK(scene.ChosenHit()->actor == floor);
        CHECK(scene.HitNear(Vec3d(Ahead.x, 0.0, FloorTop)));
    }
}

TEST(TargetGroundActor_RefusesSteepGround) {
    GroundScene scene;
    const ObjectHandle ramp = scene.Blocker(Ahead, Vec3d(200.0, 200.0, 10.0));
    scene.Turn(ramp, Rotator<double>(30.0, 0.0, 0.0));
    const ObjectHandle lookout = scene.Lookout(Vec3d(0.0, 0.0, 500.0), Ahead);
    const auto pick = [&](double slope, double radius) noexcept {
        scene.chosen.Reset();
        CHECK(scene.Ground([&](TargetGroundActor& actor) noexcept {
            actor.source.object = lookout;
            actor.maxSlope = slope;
            actor.collisionRadius = radius;
        }) == ErrorCode::None);
        return scene.ChosenHit();
    };
    CHECK(pick(20.0, 0.0) == nullptr);
    const HitResult* hit = pick(30.0, 0.0);
    REQUIRE(hit != nullptr);
    CHECK(hit->actor == ramp);
    const Vec3d aimed = hit->location;
    // 크기가 있어도 기울어진 면에 바로 선다. 구가 면에 옆으로 닿으므로 밑은 면보다 높다.
    CHECK(pick(20.0, Radius) == nullptr);
    hit = pick(40.0, Radius);
    REQUIRE(hit != nullptr);
    CHECK(hit->actor == ramp && math::IsNearlyZero(hit->location.x - aimed.x, SweepTolerance));
    const double lifted = Radius * (1.0 / math::Cos(math::DegreesToRadians(30.0)) - 1.0);
    CHECK(math::IsNearlyZero(hit->location.z - aimed.z - lifted, SweepTolerance));
}

TEST(TargetGroundActor_FindsRoomForTheShape) {
    GroundScene scene;
    const ObjectHandle floor = scene.Floor();
    double height = 0.0;
    const auto pick = [&]() noexcept {
        scene.chosen.Reset();
        CHECK(scene.Ground([&](TargetGroundActor& actor) noexcept {
            actor.collisionRadius = Radius;
            actor.collisionHeight = height;
        }) == ErrorCode::None);
    };
    // 빈 바닥에서는 겨눈 자리 그대로다.
    const double open = Range - Gap;
    pick();
    CHECK(scene.Stands(floor, open - SweepTolerance, open + SweepTolerance));
    // 낮은 천장 아래에는 낮은 것만 선다.
    const ObjectHandle ceiling = scene.Blocker(Vec3d(850.0, 0.0, 70.0), Vec3d(250.0, 200.0, 10.0));
    height = 100.0;
    pick();
    CHECK(scene.Stands(floor, open - SweepTolerance, open + SweepTolerance));
    height = 300.0;
    pick();
    CHECK(scene.Stands(floor, 480.0, 550.0));
    REQUIRE(scene.TheWorld().DestroyActor(ceiling));
    // Pawn과 겹치지 않는다. 그 캡슐의 반지름은 34다.
    height = 0.0;
    const ObjectHandle pawn = scene.SpawnPawn(Vec3d(700.0, 0.0, 0.0));
    pick();
    CHECK(scene.Stands(floor, 560.0, 700.0 - 34.0 - Radius + 1.0));
    REQUIRE(scene.TheWorld().DestroyActor(pawn));
    // 벽에서 반지름만큼 떨어진다.
    const ObjectHandle wall = scene.Blocker(Ahead, WallHalf);
    const double face = Ahead.x - WallHalf.x;
    pick();
    CHECK(scene.Stands(floor, face - Radius * 2.0 + 1.0, face - Radius));
    // 당기면 몸과 겹치는 자리다.
    REQUIRE(scene.TheWorld().DestroyActor(wall));
    (void)scene.Blocker(Vec3d(Radius * 2.0, 0.0, 0.0), WallHalf);
    pick();
    CHECK(scene.ChosenHit() == nullptr &&
          scene.Noted("chosen chosen chosen chosen chosen cancelled"));
}

TEST(TargetGroundActor_RefusesBadSettings) {
    GroundScene scene;
    const double nothing = platform::PlatformMath::QuietNaN<double>();
    for (const double bad : {-1.0, nothing}) {
        CHECK(scene.Ground([&](TargetGroundActor& actor) noexcept {
            actor.collisionRadius = bad;
        }) == ErrorCode::InvalidArgument);
        CHECK(scene.Ground([&](TargetGroundActor& actor) noexcept {
            actor.collisionHeight = bad;
        }) == ErrorCode::InvalidArgument);
        CHECK(scene.Ground([&](TargetGroundActor& actor) noexcept { actor.maxSlope = bad; }) ==
              ErrorCode::InvalidArgument);
        CHECK(scene.Ground([&](TargetGroundActor& actor) noexcept { actor.maxRange = bad; }) ==
              ErrorCode::InvalidArgument);
    }

    CHECK(scene.Ground([](TargetGroundActor& actor) noexcept { actor.maxSlope = 90.5; }) ==
          ErrorCode::InvalidArgument);
}

} // namespace ability_target_ground_tests_file

} // namespace rocks::test
