#include "AbilityTargetingTestSupport.h"

#include <Abilities/TargetRadiusActor.generated.h>
#include <Abilities/TargetRadiusActor.h>
#include <Abilities/TargetTraceActor.generated.h>
#include <Abilities/TargetTraceActor.h>
#include <Base/InitializerList.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Camera/SpringArmComponent.generated.h>
#include <World/Camera/SpringArmComponent.h>

// 엔진이 주는 조준 Actor가 무엇을 고르는지다(Docs/Design/Abilities 7.4절).
namespace rocks::test {

namespace ability_target_actor_tests_file {

namespace {

using ability_test::AbilityTargetingScene;

constexpr double Range = 1000.0;
constexpr double Tolerance = 0.1; // cm
constexpr Vec3d Ahead(500.0, 0.0, 0.0);
// 카메라가 보는 높이에만 있는 얇은 것과, 총구 높이만 막는 낮은 것이다.
constexpr double EyeHeight = 64.0;
constexpr Vec3d Thin(10.0, 100.0, 20.0);

struct TargetScene : AbilityTargetingScene {
    // 원점의 Character를 몸으로 삼는다. 조종하는 Controller는 앞(+X)을 본다.
    void Control(const Rotator<double>& view = {}) noexcept {
        avatar = EmbodyCharacter();
        // 떨어지지 않게 한다.
        Movement(avatar).SetMovementMode(MovementMode::Flying);
        const auto made = TheWorld().SpawnActor<Controller>();
        if (!made) {
            platform::Fatal("Test controller could not be spawned");
        }

        controller = made.Value();
        Controller& driver = world.Get<Controller>(controller);
        if (!driver.Possess(avatar)) {
            platform::Fatal("Test controller could not possess");
        }

        driver.SetControlRotation(view);
    }

    // 막는 상자의 Actor다.
    ObjectHandle Blocker(const Vec3d& location, const Vec3d& halfExtent) noexcept {
        return OwnerOf(Box(location, CollisionResponse::Block, halfExtent));
    }

    template <class Edit>
    ErrorCode Trace(const Edit& edit, TargetConfirm confirm = TargetConfirm::Instant) noexcept {
        return Target<TargetTraceActor>({.confirm = confirm},
                                        [&](TargetTraceActor& actor) noexcept {
                                            actor.maxRange = Range;
                                            edit(actor);
                                        });
    }

    ErrorCode Trace() noexcept {
        return Trace([](TargetTraceActor&) noexcept {});
    }

    template <class Edit>
    ErrorCode Around(double radius, const Edit& edit) noexcept {
        return Target<TargetRadiusActor>({.confirm = TargetConfirm::Instant},
                                         [&](TargetRadiusActor& actor) noexcept {
                                             actor.radius = radius;
                                             edit(actor);
                                         });
    }

    // 고른 맞은 자리가 expected에 가까운지다.
    bool HitNear(const Vec3d& expected) const noexcept {
        const HitResult* const hit = ChosenHit();
        return hit != nullptr && (hit->location - expected).Length() <= Tolerance;
    }

    ObjectHandle SpawnPawn(const Vec3d& location) noexcept {
        const auto actor = TheWorld().SpawnActor<Character>(
            SpawnParams::At(Transform(Quatd::Identity(), location, Vec3d::One())));
        if (!actor) {
            platform::Fatal("Test pawn could not be spawned");
        }

        Movement(actor.Value()).SetMovementMode(MovementMode::Flying);
        return actor.Value();
    }

    ObjectHandle avatar{};
    ObjectHandle controller{};
};

} // namespace

// --- 바라보는 곳 ---

// 조종하는 이가 없으면 시작점의 앞을 본다.
TEST(TargetTraceActor_LooksAheadWithoutAController) {
    TargetScene scene;
    (void)scene.EmbodyBox();
    const ObjectHandle wall = scene.Blocker(Ahead, Vec3d(10.0, 10.0, 10.0));
    REQUIRE(scene.Trace() == ErrorCode::None);
    REQUIRE(scene.Noted("chosen") && scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == wall && scene.ChosenHit()->blockingHit);
    CHECK(scene.HitNear(Ahead - Vec3d(10.0, 0.0, 0.0)));
    // 시작점이 돌면 그쪽을 본다. 맞지 않으면 끝난 자리다.
    REQUIRE(scene.Trace([&](TargetTraceActor& actor) noexcept {
        actor.source.offset = Vec3d(0.0, 0.0, 50.0);
    }) == ErrorCode::None);
    CHECK(scene.ChosenHit() != nullptr && scene.ChosenHit()->actor.IsNull() &&
          !scene.ChosenHit()->blockingHit && scene.HitNear(Vec3d(Range, 0.0, 50.0)));
}

// 카메라가 보는 점으로 몸에서 쏜다. 몸 앞을 가로막은 것을 맞는다.
TEST(TargetTraceActor_AimsFromTheBodyAtWhatTheCameraSees) {
    TargetScene scene;
    scene.Control();
    const Vec3d eye(0.0, 0.0, EyeHeight);
    const ObjectHandle seen = scene.Blocker(Ahead + eye, Thin);
    REQUIRE(scene.Trace() == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == seen);
    CHECK(scene.HitNear(Ahead + eye - Vec3d(Thin.x, 0.0, 0.0)));
    CHECK((scene.ChosenHit()->traceStart - Vec3d()).Length() <= Tolerance);
    // 카메라에는 보이지 않는 낮은 것이다.
    const ObjectHandle low = scene.Blocker(Vec3d(200.0, 0.0, 0.0), Vec3d(10.0, 100.0, 40.0));
    REQUIRE(scene.Trace() == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == low);
}

// 카메라가 뒤에 있어도 사거리만큼 앞까지 보고, 사거리 밖의 것은 겨누지 않는다.
TEST(TargetTraceActor_StaysInRange) {
    TargetScene scene;
    scene.Control();
    const Vec3d eye(0.0, 0.0, EyeHeight);
    REQUIRE(scene.Trace() == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    // 바라보는 선이 사거리의 구를 벗어나는 자리다.
    const double reach = math::Sqrt(Range * Range - EyeHeight * EyeHeight);
    CHECK(scene.HitNear(Vec3d(reach, 0.0, EyeHeight)));
    (void)scene.Blocker(Vec3d(Range + 50.0, 0.0, 0.0) + eye, Thin);
    REQUIRE(scene.Trace() == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor.IsNull() && scene.HitNear(Vec3d(reach, 0.0, EyeHeight)));
}

TEST(TargetTraceActor_KeepsThePitchOfTheView) {
    TargetScene scene;
    scene.Control();
    // 가까운 것을 보면 몸에서 가파르게 올려 쏜다. 끄면 그러지 않는다.
    const Vec3d seen(100.0, 0.0, EyeHeight);
    (void)scene.Blocker(seen, Vec3d(5.0, 5.0, 5.0));
    REQUIRE(scene.Trace() == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.HitNear(seen - Vec3d(5.0, 0.0, 0.0)));
    REQUIRE(scene.Trace([](TargetTraceActor& actor) noexcept {
        actor.traceAffectsAimPitch = false;
    }) == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    const double reach = math::Sqrt(Range * Range - EyeHeight * EyeHeight);
    CHECK(scene.ChosenHit()->actor.IsNull() && scene.HitNear(Vec3d(reach, 0.0, EyeHeight)));
}

// --- 무엇을 맞는가 ---

TEST(TargetTraceActor_PicksTheFirstThatPasses) {
    TargetScene scene;
    (void)scene.EmbodyBox();
    const Vec3d half(10.0, 10.0, 10.0);
    const ObjectHandle veil = scene.OwnerOf(scene.Box(Vec3d(100.0, 0.0, 0.0)));
    const ObjectHandle wall = scene.Blocker(Vec3d(300.0, 0.0, 0.0), half);
    (void)scene.Blocker(Ahead, half);
    // 겹치기만 하는 것도 맞는다.
    REQUIRE(scene.Trace() == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == veil && !scene.ChosenHit()->blockingHit);
    // 겹친 것이 걸러지면 그 뒤를, 막은 것이 걸러지면 거기까지를 본다.
    REQUIRE(scene.TheWorld().DestroyActor(veil));
    REQUIRE(scene.Trace() == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == wall);
    REQUIRE(scene.Trace([](TargetTraceActor& actor) noexcept {
        actor.filter.requiredClass = ClassRef<Actor>::Of<Pawn>();
    }) == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor.IsNull() && scene.HitNear(Vec3d(290.0, 0.0, 0.0)));
}

TEST(TargetTraceActor_CanInsistOnAHit) {
    TargetScene scene;
    (void)scene.EmbodyBox();
    REQUIRE(scene.Trace([](TargetTraceActor& actor) noexcept { actor.needsHit = true; },
                        TargetConfirm::Ask) == ErrorCode::None);
    const auto& aim = scene.world.Get<TargetTraceActor>(scene.aim);
    CHECK(scene.Abilities().Confirm() && scene.Noted("") && !aim.HasHit());
    CHECK((aim.Aim().location - Vec3d(Range, 0.0, 0.0)).Length() <= Tolerance);
    // 확인할 때 다시 겨누므로 방금 온 것도 맞는다.
    const ObjectHandle wall = scene.Blocker(Ahead, Vec3d(10.0, 10.0, 10.0));
    CHECK(scene.Abilities().Confirm() && scene.Noted("chosen"));
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == wall && aim.HasHit());
}

TEST(TargetTraceActor_SweepsWithARadius) {
    TargetScene scene;
    (void)scene.EmbodyBox();
    const ObjectHandle beside =
        scene.Blocker(Ahead + Vec3d(0.0, 25.0, 0.0), Vec3d(10.0, 10.0, 10.0));
    REQUIRE(scene.Trace() == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor.IsNull());
    REQUIRE(scene.Trace([](TargetTraceActor& actor) noexcept { actor.radius = 20.0; }) ==
            ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == beside);
}

TEST(TargetTraceActor_UsesACollisionProfile) {
    TargetScene scene;
    (void)scene.EmbodyBox();
    // Pawn 프로필은 Pawn을 막고, 상자의 응답이 Pawn만 무시한다.
    const ObjectHandle box = scene.Box(Ahead, CollisionResponse::Block);
    REQUIRE(scene.world.Get<BoxComponent>(box).SetCollisionResponseToChannel(
        CollisionChannel::Pawn, CollisionResponse::Ignore));
    REQUIRE(scene.Trace() == ErrorCode::None);
    CHECK(scene.ChosenHit() != nullptr && scene.ChosenHit()->component == box);
    const auto profile = scene.world.names.TryIntern("Pawn");
    REQUIRE(profile);
    REQUIRE(scene.Trace([&](TargetTraceActor& actor) noexcept {
        actor.collisionProfile = profile.Value();
    }) == ErrorCode::None);
    CHECK(scene.ChosenHit() != nullptr && scene.ChosenHit()->component.IsNull());
}

// --- 시작하는 자리 ---

TEST(AbilityTargetSource_StartsWhereItIsTold) {
    TargetScene scene;
    (void)scene.EmbodyBox();
    const Vec3d place(0.0, 300.0, 0.0);
    // 다른 Actor에서 쏘면 그 Actor는 맞지 않는다.
    const ObjectHandle turret = scene.Blocker(place, Vec3d(10.0, 10.0, 10.0));
    REQUIRE(scene.Trace([&](TargetTraceActor& actor) noexcept { actor.source.object = turret; }) ==
            ErrorCode::None);
    CHECK(scene.HitNear(place + Vec3d(Range, 0.0, 0.0)));

    // socket은 그것을 가진 컴포넌트를 찾아 쓴다. 팔의 끝은 뒤로 TargetArmLength만큼이다.
    const auto arm = scene.TheWorld().AddComponent<SpringArmComponent>(turret);
    REQUIRE(arm);
    const auto end = scene.world.Get<SpringArmComponent>(arm.Value())
                         .GetSocketTransform(SpringArmComponent::SocketName, TransformSpace::World);
    REQUIRE(end);
    const auto socket = scene.world.names.TryIntern(SpringArmComponent::SocketName);
    const auto unknown = scene.world.names.TryIntern("Muzzle");
    REQUIRE(socket && unknown);
    REQUIRE(scene.Trace([&](TargetTraceActor& actor) noexcept {
        actor.source.object = turret;
        actor.source.socket = socket.Value();
        actor.source.offset = Vec3d(0.0, 0.0, 50.0);
    }) == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK((scene.ChosenHit()->traceStart - end.Value().translation - Vec3d(0.0, 0.0, 50.0))
              .Length() <= Tolerance);

    // 없는 socket은 한 번 알리고 object의 자리를 쓴다.
    ability_test::AbilityLogs logs;
    REQUIRE(scene.Trace([&](TargetTraceActor& actor) noexcept {
        actor.source.object = turret;
        actor.source.socket = unknown.Value();
    }) == ErrorCode::None);
    CHECK(logs.Took(0, 1, "Muzzle"));
    CHECK((scene.ChosenHit()->traceStart - place).Length() <= Tolerance);
    // object가 사라졌으면 몸에서 쏜다.
    REQUIRE(scene.TheWorld().DestroyActor(turret));
    scene.Frame();
    REQUIRE(scene.Trace([&](TargetTraceActor& actor) noexcept { actor.source.object = turret; }) ==
            ErrorCode::None);
    CHECK((scene.ChosenHit()->traceStart - Vec3d()).Length() <= Tolerance);
}

// --- 둘레 ---

TEST(TargetRadiusActor_PicksPawnsNearestFirst) {
    TargetScene scene;
    const ObjectHandle self = scene.EmbodyCharacter();
    scene.Movement(self).SetMovementMode(MovementMode::Flying);
    const ObjectHandle far = scene.SpawnPawn(Vec3d(0.0, 400.0, 0.0));
    const ObjectHandle close = scene.SpawnPawn(Vec3d(200.0, 0.0, 0.0));
    const ObjectHandle outside = scene.SpawnPawn(Vec3d(-900.0, 0.0, 0.0));
    (void)outside;
    const ObjectHandle crate = scene.Blocker(Vec3d(0.0, -100.0, 0.0), Vec3d(10.0, 10.0, 10.0));
    const auto same = [](TargetRadiusActor&) noexcept {};
    REQUIRE(scene.Around(500.0, same) == ErrorCode::None);
    CHECK(scene.ChoseActors({self, close, far}));
    REQUIRE(scene.Around(500.0, [](TargetRadiusActor& actor) noexcept {
        actor.filter.self = AbilityTargetSelf::ExceptSelf;
    }) == ErrorCode::None);
    CHECK(scene.ChoseActors({close, far}));
    // 모든 물체면 상자도 고른다.
    REQUIRE(scene.Around(250.0, [](TargetRadiusActor& actor) noexcept {
        actor.pawnsOnly = false;
        actor.filter.self = AbilityTargetSelf::ExceptSelf;
    }) == ErrorCode::None);
    CHECK(scene.ChoseActors({crate, close}));
    // 가운데를 함께 적는다.
    const Vec3d middle(-500.0, 500.0, 0.0);
    REQUIRE(scene.Around(520.0, [&](TargetRadiusActor& actor) noexcept {
        actor.source.offset = middle;
    }) == ErrorCode::None);
    REQUIRE(scene.ChoseActors({far}));
    const AbilityTargetActors* const found = scene.chosen.Value().Find<AbilityTargetActors>(0);
    REQUIRE(found != nullptr && found->origin.HasValue());
    CHECK((found->origin.Value() - middle).Length() <= Tolerance);
    // 아무도 없으면 빈 목록이다.
    REQUIRE(scene.Around(10.0, [&](TargetRadiusActor& actor) noexcept {
        actor.source.offset = middle;
    }) == ErrorCode::None);
    CHECK(scene.ChosenSize() == 0);
}

// 화면에 그려도 고르는 것은 같다.
TEST(TargetActors_DrawWhatTheyFind) {
    TargetScene scene;
    const ObjectHandle self = scene.EmbodyCharacter();
    REQUIRE(scene.Trace([](TargetTraceActor& actor) noexcept { actor.debugDraw = true; },
                        TargetConfirm::Ask) == ErrorCode::None);
    scene.Frame();
    CHECK(scene.Abilities().Confirm() && scene.Noted("chosen"));
    REQUIRE(scene.Around(100.0, [](TargetRadiusActor& actor) noexcept {
        actor.debugDraw = true;
    }) == ErrorCode::None);
    CHECK(scene.ChoseActors({self}));
}

} // namespace ability_target_actor_tests_file

} // namespace rocks::test
