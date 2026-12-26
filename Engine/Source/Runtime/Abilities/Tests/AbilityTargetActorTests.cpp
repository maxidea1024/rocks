#include "AbilityAimTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Text/Name.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Platform/PlatformMath.h>
#include <World/Camera/SpringArmComponent.generated.h>
#include <World/Camera/SpringArmComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// 엔진이 주는 조준 Actor가 무엇을 고르는지다(Docs/Design/Abilities 7.4절).
namespace rocks::test {

namespace ability_target_actor_tests_file {

namespace {

using ability_test::Ahead;
using ability_test::EyeHeight;
using ability_test::Range;
using ability_test::TargetScene;
using ability_test::Thin;
using ability_test::Tolerance;

// Pawn을 고르지 않는다.
void ExceptPawns(TargetTraceActor& actor) noexcept {
    actor.filter.requiredClass = ClassRef<Actor>::Of<Pawn>();
    actor.filter.reversed = true;
}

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

// 카메라가 몸에서 떨어진 시작점보다 앞에 있으면 시작점의 사거리 밖을 볼 수 있다.
TEST(TargetTraceActor_KeepsTheRangeOfAFarSource) {
    TargetScene scene;
    scene.Control();
    const Vec3d behind(-900.0, 0.0, 0.0);
    (void)scene.Blocker(Ahead + Vec3d(0.0, 0.0, EyeHeight), Thin);
    REQUIRE(scene.Trace([&](TargetTraceActor& actor) noexcept { actor.source.offset = behind; }) ==
            ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor.IsNull());
    CHECK(math::IsNearlyZero((scene.ChosenHit()->location - behind).Length() - Range, Tolerance));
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
    // 겹치기만 하는 것은 프로필을 정했을 때만 맞는다.
    REQUIRE(scene.Trace() == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == wall && scene.ChosenHit()->blockingHit);
    const auto profile = scene.world.names.TryIntern("BlockAll");
    REQUIRE(profile);
    const auto usesProfile = [&](TargetTraceActor& actor) noexcept {
        actor.collisionProfile = profile.Value();
    };
    REQUIRE(scene.Trace(usesProfile) == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == veil && !scene.ChosenHit()->blockingHit);
    // 겹친 것이 걸러지면 그 뒤를, 막은 것이 걸러지면 거기까지를 본다.
    REQUIRE(scene.TheWorld().DestroyActor(veil));
    const ObjectHandle ghost = scene.SpawnPawn(Vec3d(100.0, 0.0, 0.0));
    REQUIRE(scene.world.Get<PrimitiveComponent>(scene.world.Get<Actor>(ghost).RootComponent())
                .SetCollisionResponseToChannel(CollisionChannel::WorldStatic,
                                               CollisionResponse::Overlap));
    REQUIRE(scene.Trace([&](TargetTraceActor& actor) noexcept {
        usesProfile(actor);
        ExceptPawns(actor);
    }) == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == wall);
    REQUIRE(scene.TheWorld().DestroyActor(ghost));
    REQUIRE(scene.Trace([](TargetTraceActor& actor) noexcept {
        actor.filter.requiredClass = ClassRef<Actor>::Of<Pawn>();
    }) == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor.IsNull() && scene.HitNear(Vec3d(290.0, 0.0, 0.0)));
}

// 떠나기로 한 것은 body가 남아 있어도 맞지 않는다. 겹겹이 있어도 그 뒤를 본다.
TEST(TargetTraceActor_LooksPastWhatIsLeaving) {
    TargetScene scene;
    (void)scene.EmbodyBox();
    const Vec3d half(10.0, 10.0, 10.0);
    const ObjectHandle first = scene.Blocker(Vec3d(100.0, 0.0, 0.0), half);
    const ObjectHandle second = scene.Blocker(Vec3d(200.0, 0.0, 0.0), half);
    const ObjectHandle wall = scene.Blocker(Vec3d(300.0, 0.0, 0.0), half);
    REQUIRE(scene.TheWorld().DestroyActor(first) && scene.TheWorld().DestroyActor(second));
    REQUIRE(scene.TheWorld().IsDestroyRequested(first));
    REQUIRE(scene.Trace() == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == wall);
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

// 엔진의 Pawn 프로필은 Visibility를 무시한다. 기본 추적은 그래도 Character를 맞는다.
TEST(TargetTraceActor_HitsCharactersByDefault) {
    TargetScene scene;
    (void)scene.EmbodyBox();
    const ObjectHandle pawn = scene.SpawnPawn(Vec3d(200.0, 0.0, 0.0));
    const ObjectHandle wall = scene.Blocker(Ahead, Vec3d(10.0, 10.0, 10.0));
    for (const double radius : {0.0, 20.0}) {
        REQUIRE(scene.Trace([&](TargetTraceActor& actor) noexcept { actor.radius = radius; }) ==
                ErrorCode::None);
        REQUIRE(scene.ChosenHit() != nullptr);
        CHECK(scene.ChosenHit()->actor == pawn && scene.ChosenHit()->blockingHit);
        // 걸러진 Pawn은 지나간다.
        REQUIRE(scene.Trace([&](TargetTraceActor& actor) noexcept {
            actor.radius = radius;
            ExceptPawns(actor);
        }) == ErrorCode::None);
        REQUIRE(scene.ChosenHit() != nullptr);
        CHECK(scene.ChosenHit()->actor == wall);
    }

    // 카메라가 본 Pawn도 몸에서 겨눈다.
    scene.Control();
    const ObjectHandle tall = scene.SpawnPawn(Vec3d(300.0, 100.0, EyeHeight));
    const Vec3d way = Vec3d(300.0, 100.0, 0.0);
    scene.world.Get<Controller>(scene.controller)
        .SetControlRotation(Rotator<double>::FromDirection(way));
    REQUIRE(scene.Trace() == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == tall);
}

// 둘레의 볼륨과 발밑의 바닥은 겨누는 것을 막지 않고, 코앞의 Pawn은 맞는다.
TEST(TargetTraceActor_StartsInsideThings) {
    TargetScene scene;
    scene.Control();
    const Vec3d around(300.0, 300.0, 300.0);
    const ObjectHandle volume =
        scene.OwnerOf(scene.Box(Vec3d(), CollisionResponse::Overlap, around));
    const ObjectHandle wall = scene.Blocker(Ahead, Vec3d(10.0, 100.0, 100.0));
    const auto profile = scene.world.names.TryIntern("BlockAll");
    REQUIRE(profile);
    for (const double radius : {0.0, 20.0}) {
        for (const Name used : {Name(), profile.Value()}) {
            REQUIRE(scene.Trace([&](TargetTraceActor& actor) noexcept {
                actor.radius = radius;
                actor.collisionProfile = used;
            }) == ErrorCode::None);
            REQUIRE(scene.ChosenHit() != nullptr);
            CHECK(scene.ChosenHit()->actor == wall);
        }
    }

    REQUIRE(scene.TheWorld().DestroyActor(wall) && scene.TheWorld().DestroyActor(volume));
    // 구가 바닥에 닿아 있다. 맞은 것이 없으면 끝까지 간다.
    (void)scene.Blocker(Vec3d(0.0, 0.0, -20.0), Vec3d(100.0, 100.0, 10.0));
    REQUIRE(scene.Trace([](TargetTraceActor& actor) noexcept { actor.radius = 20.0; }) ==
            ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor.IsNull());
    CHECK(math::IsNearlyZero((scene.ChosenHit()->location - Vec3d()).Length() - Range, Tolerance));
    // 구가 시작부터 Pawn과 겹친다.
    const ObjectHandle close = scene.SpawnPawn(Vec3d(45.0, 0.0, 0.0));
    REQUIRE(scene.Trace([](TargetTraceActor& actor) noexcept { actor.radius = 20.0; }) ==
            ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == close);
}

// 구가 처음부터 닿아 있는 것은 앞에 있을 때만 맞는다.
TEST(TargetTraceActor_SweepsFromATouch) {
    TargetScene scene;
    (void)scene.EmbodyBox();
    const auto swept = [](TargetTraceActor& actor) noexcept { actor.radius = 20.0; };
    const ObjectHandle enemy = scene.SpawnPawn(Vec3d(200.0, 0.0, 0.0));
    // 등 뒤와 옆에 붙은 Pawn이다. 캡슐의 반지름은 34다.
    const ObjectHandle behind = scene.SpawnPawn(Vec3d(-45.0, 0.0, 0.0));
    const ObjectHandle beside = scene.SpawnPawn(Vec3d(-5.0, 50.0, 0.0));
    REQUIRE(scene.Trace(swept) == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == enemy);
    REQUIRE(scene.TheWorld().DestroyActor(behind) && scene.TheWorld().DestroyActor(beside));
    // 비스듬히 앞에 붙은 것은 가운데의 선이 비켜 가도 맞는다.
    const ObjectHandle aslant = scene.SpawnPawn(Vec3d(20.0, 45.0, 0.0));
    REQUIRE(scene.Trace(swept) == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == aslant);
    REQUIRE(scene.TheWorld().DestroyActor(aslant));
    // 붙어 선 벽에 막힌다. 그 뒤의 Pawn은 고르지 않는다.
    const ObjectHandle wall = scene.Blocker(Vec3d(25.0, 0.0, 0.0), Vec3d(10.0, 100.0, 100.0));
    REQUIRE(scene.Trace(swept) == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == wall && scene.HitNear(Vec3d()));
    REQUIRE(scene.Trace([&](TargetTraceActor& actor) noexcept {
        swept(actor);
        actor.filter.requiredClass = ClassRef<Actor>::Of<Pawn>();
    }) == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor.IsNull() && scene.HitNear(Vec3d()));
}

// 카메라와 시작점 사이에 선 것을 겨누느라 뒤로 쏘지 않는다.
TEST(TargetTraceActor_LooksPastWhatIsBehindTheSource) {
    TargetScene scene;
    scene.Control();
    (void)scene.SpawnPawn(Vec3d(100.0, 0.0, 0.0));
    const Vec3d eye(0.0, 0.0, EyeHeight);
    const ObjectHandle seen = scene.Blocker(Ahead + eye, Thin);
    REQUIRE(scene.Trace([](TargetTraceActor& actor) noexcept {
        actor.source.offset = Vec3d(200.0, 0.0, 0.0);
    }) == ErrorCode::None);
    REQUIRE(scene.ChosenHit() != nullptr);
    CHECK(scene.ChosenHit()->actor == seen);
    CHECK(scene.HitNear(Ahead + eye - Vec3d(Thin.x, 0.0, 0.0)));
}

TEST(TargetActors_RefuseBadSettings) {
    TargetScene scene;
    (void)scene.EmbodyBox();
    const double nothing = platform::PlatformMath::QuietNaN<double>();
    const auto unknown = scene.world.names.TryIntern("Nowhere");
    REQUIRE(unknown);
    for (const double bad : {-1.0, nothing}) {
        CHECK(scene.Trace([&](TargetTraceActor& actor) noexcept { actor.maxRange = bad; }) ==
              ErrorCode::InvalidArgument);
        CHECK(scene.Trace([&](TargetTraceActor& actor) noexcept { actor.radius = bad; }) ==
              ErrorCode::InvalidArgument);
        CHECK(scene.Around(bad, [](TargetRadiusActor&) noexcept {}) == ErrorCode::InvalidArgument);
    }

    CHECK(scene.Trace([&](TargetTraceActor& actor) noexcept {
        actor.collisionProfile = unknown.Value();
    }) == ErrorCode::NotFound);
    CHECK(scene.IsGone(scene.aim) && scene.Noted(""));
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

    // 컴포넌트에서 쏴도 그 Actor는 맞지 않는다. 시작점이 돌면 offset과 보는 곳도 돈다.
    const ObjectHandle barrel = scene.world.Get<Actor>(turret).RootComponent();
    REQUIRE(scene.world.Get<SceneComponent>(barrel).SetWorldLocationAndRotation(
        place, Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()));
    REQUIRE(scene.Trace([&](TargetTraceActor& actor) noexcept {
        actor.source.object = barrel;
        actor.source.offset = Vec3d(20.0, 0.0, 0.0);
    }) == ErrorCode::None);
    CHECK(scene.HitNear(place + Vec3d(0.0, 20.0 + Range, 0.0)));
    REQUIRE(scene.world.Get<SceneComponent>(barrel).SetWorldLocationAndRotation(place,
                                                                                Quatd::Identity()));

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
