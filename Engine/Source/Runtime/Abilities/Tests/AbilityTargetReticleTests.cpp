#include "AbilityAimTestSupport.h"

#include <AbilitiesTestFixtures/TestTargetReticle.generated.h>
#include <AbilitiesTestFixtures/TestTargetReticle.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

// 겨누는 자리에 두는 가늠쇠다(Docs/Design/Abilities 7.4절).
namespace rocks::test {

namespace ability_target_reticle_tests_file {

namespace {

using abilities_fixture::TestTargetReticle;
using ability_test::Ahead;
using ability_test::Range;
using ability_test::TargetScene;
using ability_test::Tolerance;

struct ReticleScene : TargetScene {
    // 가늠쇠를 두고 물어보며 조준한다.
    template <class Edit>
    ErrorCode Show(const Edit& edit) noexcept {
        return Trace(
            [&](TargetTraceActor& actor) noexcept {
                actor.reticleClass = ClassRef<TargetReticle>::Of<TestTargetReticle>();
                edit(actor);
            },
            TargetConfirm::Ask);
    }

    ErrorCode Show() noexcept {
        return Show([](TargetTraceActor&) noexcept {});
    }

    TestTargetReticle& Reticle() noexcept {
        return world.Get<TestTargetReticle>(world.Get<AbilityTargetActor>(aim).Reticle());
    }

    SceneComponent& ReticleRoot() noexcept {
        return world.Get<SceneComponent>(Reticle().RootComponent());
    }

    bool ReticleNear(const Vec3d& expected) noexcept {
        return (Reticle().ActorLocation() - expected).Length() <= Tolerance;
    }

    bool ReticleLooks(const Vec3d& way) noexcept {
        const auto direction = way.TryNormalize();
        const Vec3d ahead = ReticleRoot().WorldQuaternion().RotateVector(Vec3d::Forward());
        return direction && (ahead - direction.Value()).Length() <= 1.0e-3;
    }
};

} // namespace

TEST(TargetReticle_FollowsTheAim) {
    ReticleScene scene;
    (void)scene.EmbodyBox();
    const ObjectHandle wall = scene.Blocker(Ahead, Vec3d(10.0, 10.0, 10.0));
    const Vec3d scale(2.0, 3.0, 4.0);
    REQUIRE(scene.Show([&](TargetTraceActor& actor) noexcept {
        actor.reticleScale = scale;
        actor.needsHit = true;
    }) == ErrorCode::None);
    TestTargetReticle& reticle = scene.Reticle();
    const Vec3d face = Ahead - Vec3d(10.0, 0.0, 0.0);
    CHECK(scene.ReticleNear(face) && reticle.Owner() == scene.aim && reticle.changes == 1);
    CHECK(reticle.CanChoose() && reticle.TargetActor() == wall);
    CHECK((reticle.awakenedAt - face).Length() <= Tolerance);
    CHECK((scene.ReticleRoot().RelativeTransform().scale - scale).Length() <= Tolerance);
    // 가늠쇠의 막는 상자에 맞지 않는다. 같은 것을 겨누면 알리지 않는다.
    scene.Frame();
    scene.Frame();
    CHECK(scene.ReticleNear(face) && reticle.TargetActor() == wall && reticle.changes == 1);
    REQUIRE(scene.TheWorld().DestroyActor(wall));
    scene.Frame();
    CHECK(scene.ReticleNear(Vec3d(Range, 0.0, 0.0)) && reticle.changes == 2);
    CHECK(!reticle.CanChoose() && reticle.TargetActor().IsNull());
    // 조준이 끝나면 없앤다.
    const ObjectHandle shown = reticle.Handle();
    CHECK(scene.Abilities().CancelTargeting() && scene.Noted("cancelled"));
    CHECK(scene.IsGone(shown));
}

TEST(TargetReticle_SnapsAndFaces) {
    ReticleScene scene;
    (void)scene.EmbodyBox();
    const Vec3d eye(0.0, 0.0, 300.0);
    const ObjectHandle pawn = scene.SpawnPawn(Ahead);
    const ObjectHandle lookout = scene.Lookout(eye, Ahead);
    REQUIRE(scene.Show([&](TargetTraceActor& actor) noexcept { actor.source.object = lookout; }) ==
            ErrorCode::None);
    TestTargetReticle& reticle = scene.Reticle();
    REQUIRE(reticle.TargetActor() == pawn);
    CHECK(!scene.ReticleNear(Ahead) && scene.ReticleLooks(Vec3d::Forward()));
    reticle.facing = TargetReticleFacing::Source;
    scene.Frame();
    CHECK(scene.ReticleLooks(eye - reticle.ActorLocation()));
    reticle.facing = TargetReticleFacing::SourceLevel;
    reticle.snapToActor = true;
    scene.Frame();
    CHECK(scene.ReticleNear(Ahead) && scene.ReticleLooks(Vec3d(-1.0, 0.0, 0.0)));
    // 겨누는 Actor가 없으면 겨눈 자리다.
    REQUIRE(scene.TheWorld().DestroyActor(pawn));
    scene.Frame();
    CHECK((reticle.ActorLocation() - eye).Length() > Range - Tolerance);
}

// 둘레를 고르는 Actor는 가운데에 둔다.
TEST(TargetReticle_MarksTheMiddleOfAnArea) {
    ReticleScene scene;
    (void)scene.EmbodyBox();
    REQUIRE(scene.Target<TargetRadiusActor>({}, [](TargetRadiusActor& actor) noexcept {
        actor.reticleClass = ClassRef<TargetReticle>::Of<TestTargetReticle>();
        actor.source.offset = Ahead;
    }) == ErrorCode::None);
    CHECK(scene.ReticleNear(Ahead) && scene.Reticle().CanChoose() &&
          scene.Reticle().TargetActor().IsNull());
}

TEST(TargetReticle_RefusesBadSettings) {
    ReticleScene scene;
    (void)scene.EmbodyBox();
    CHECK(scene.Show([](TargetTraceActor& actor) noexcept {
        actor.reticleClass = ClassRef<TargetReticle>(TypeId{Guid{5, 6}});
    }) == ErrorCode::NotFound);
    CHECK(scene.Show([](TargetTraceActor& actor) noexcept {
        actor.reticleClass = ClassRef<TargetReticle>(TypeIdOf<Character>());
    }) == ErrorCode::InvalidArgument);
    CHECK(scene.Show([](TargetTraceActor& actor) noexcept {
        actor.reticleScale.x = platform::PlatformMath::QuietNaN<double>();
    }) == ErrorCode::InvalidArgument);
}

// 가늠쇠의 재정의가 능력을 끝내도 남는 것이 없다.
TEST(TargetReticle_MayEndTheAbility) {
    ReticleScene scene;
    (void)scene.EmbodyBox();
    for (const bool confirming : {false, true}) {
        REQUIRE(scene.Running().IsActive() || scene.Started(scene.ability));
        REQUIRE(scene.Show() == ErrorCode::None);
        const ObjectHandle shown = scene.Reticle().Handle();
        auto hook = Function<void()>::TryCreate(scene.world.system,
                                                [&]() noexcept { (void)scene.Running().End(); });
        REQUIRE(hook);
        scene.Reticle().hook = Move(hook.Value());
        const ObjectHandle wall = scene.Blocker(Ahead, Vec3d(10.0, 10.0, 10.0));
        if (confirming) {
            (void)scene.Abilities().Confirm();
        } else {
            scene.Frame();
        }

        CHECK(!scene.Running().IsActive() && scene.Noted(""));
        CHECK(scene.IsGone(shown) && scene.IsGone(scene.aim));
        REQUIRE(scene.TheWorld().DestroyActor(wall));
        scene.Frame();
    }
}

} // namespace ability_target_reticle_tests_file

} // namespace rocks::test
