#include "AbilityBodyTestSupport.h"

#include <Abilities/MovementModeChange.h>
#include <Abilities/Tasks/WaitMovementModeTask.h>
#include <Abilities/Tasks/WaitTouchTask.h>
#include <Abilities/Tasks/WaitVelocityTask.h>
#include <Base/InitializerList.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <Platform/PlatformMath.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/MovementComponent.h>
#include <World/Movement/ProjectileMovementComponent.generated.h>
#include <World/Movement/ProjectileMovementComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// 몸이 닿고 움직이는 것을 기다리는 능력 task다(Docs/Design/Abilities 7.2절).
namespace rocks::test {

namespace ability_wait_body_task_tests_file {

namespace {

using ability_test::AbilityBodyScene;
using When = WaitTouchTask::When;

constexpr double FarX = 200.0;
constexpr Vec3d Far(FarX, 0.0, 0.0);
constexpr TypeId UnknownClass{Guid{5, 6}};

struct TouchScene : AbilityBodyScene {
    // 닿은 상대를 last에 적고 word를 남긴다.
    Result<void> Wait(const WaitTouchTask::Options& options, StringView word) noexcept {
        auto task =
            WaitTouchTask::Start(Running(), options, [this, word](const HitResult& hit) noexcept {
                last = hit;
                Note(word);
            });
        return task ? Result<void>::Success() : Result<void>::Failure(task.Error());
    }

    // 마지막에 들은 상대가 component인지다.
    bool TouchedBy(ObjectHandle component) noexcept {
        return last.component == component && last.actor == OwnerOf(component);
    }

    HitResult last;
};

struct ModeScene : AbilityBodyScene {
    bool Wait(const WaitMovementModeTask::Options& options, StringView word) noexcept {
        return WaitMovementModeTask::Start(Running(), options,
                                           [this, word](const MovementModeChange& change) noexcept {
                                               last = change;
                                               Note(word);
                                           })
            .IsOk();
    }

    bool Changed(MovementMode previous, MovementMode now) const noexcept {
        return last.previous == previous && last.now == now;
    }

    MovementModeChange last;
};

// 몸에 이동 컴포넌트가 있고 저절로 움직이지 않는다.
struct VelocityScene : AbilityBodyScene {
    VelocityScene() noexcept {
        const ObjectHandle actor = world.Spawn();
        const auto added = TheWorld().AddComponent<ProjectileMovementComponent>(actor);
        if (!added) {
            platform::Fatal("Test movement could not be added");
        }

        movement = added.Value();
        Embody(actor);
    }

    void Move(const Vec3d& velocity) noexcept {
        if (!world.Get<MovementComponent>(movement).SetVelocity(velocity)) {
            platform::Fatal("Test velocity could not be set");
        }
    }

    ErrorCode Wait(const WaitVelocityTask::Options& options, StringView word = "fast") noexcept {
        return WaitVelocityTask::Start(Running(), options, Noting(word)).Error();
    }

    ObjectHandle movement;
};

} // namespace

// --- 닿음 ---

TEST(WaitTouchTask_HearsNewOverlaps) {
    TouchScene scene;
    (void)scene.EmbodyBox();
    const ObjectHandle inside = scene.Box(Vec3d(5.0, 0.0, 0.0));
    const ObjectHandle enemy = scene.Box(Far);
    scene.Frame();
    // 이미 겹친 것은 듣지 않는다.
    REQUIRE(scene.Wait({}, "once") && scene.Wait({.once = false}, "each"));
    CHECK(scene.Noted(""));
    scene.Shift(enemy, -Far);
    CHECK(scene.Noted("once each") && scene.TouchedBy(enemy));
    // 쓸고 가다 닿은 것이 아니면 상대의 자리를 안다.
    CHECK((scene.last.location - Vec3d()).Length() <= scene.PlaceTolerance);
    scene.Shift(enemy, Far);
    CHECK(scene.Noted(""));
    scene.Shift(enemy, -Far);
    CHECK(scene.Noted("each"));
    // 몸이 움직여 닿은 것도 듣는다. 한 번 나갔다 온 것은 새로 닿은 것이다.
    scene.Shift(inside, Far * 2.0);
    scene.Shift(inside, Far * -2.0);
    CHECK(scene.Noted("each") && scene.TouchedBy(inside));
    REQUIRE(scene.Running().End());
    scene.Shift(enemy, Far);
    scene.Shift(enemy, -Far);
    CHECK(scene.Noted(""));
}

TEST(WaitTouchTask_HearsEnds) {
    TouchScene scene;
    (void)scene.EmbodyBox();
    const ObjectHandle first = scene.Box(Vec3d());
    const ObjectHandle second = scene.Box(Vec3d());
    scene.Frame();
    REQUIRE(scene.Wait({.when = When::OverlapEnded, .once = false}, "left"));
    scene.Shift(first, Far);
    CHECK(scene.Noted("left") && scene.TouchedBy(first));
    CHECK((scene.last.location - Far).Length() <= scene.PlaceTolerance);
    // 상대가 사라져서 끝난 것도 듣는다.
    const ObjectHandle gone = scene.OwnerOf(second);
    REQUIRE(scene.TheWorld().DestroyActor(gone));
    scene.Frame();
    CHECK(scene.Noted("left") && scene.last.actor == gone && scene.last.component == second);
}

// 몸이 사라지는 것은 상대가 나간 것이 아니다.
TEST(WaitTouchTask_IgnoresEndsOfItsOwnBody) {
    TouchScene scene;
    const ObjectHandle body = scene.EmbodyBox();
    (void)scene.Box(Vec3d());
    scene.Frame();
    REQUIRE(scene.Wait({.when = When::OverlapEnded, .once = false}, "left"));
    REQUIRE(scene.TheWorld().DestroyActor(scene.OwnerOf(body)));
    scene.Frame();
    CHECK(scene.Noted(""));
}

TEST(WaitTouchTask_HearsHits) {
    TouchScene scene;
    const ObjectHandle body = scene.EmbodyBox(CollisionResponse::Block);
    const ObjectHandle wall = scene.Box(Far, CollisionResponse::Block);
    const ObjectHandle crate = scene.Box(-Far, CollisionResponse::Block);
    REQUIRE(scene.Wait({.when = When::Hit, .once = false}, "hit"));
    scene.Shift(body, Far * 2.0, true);
    CHECK(scene.Noted("hit") && scene.TouchedBy(wall) && scene.last.blockingHit);
    // 상대가 움직여 부딪쳐도 hit는 상대를 가리킨다.
    scene.Shift(crate, Far * 3.0, true);
    CHECK(scene.Noted("hit") && scene.TouchedBy(crate) && scene.last.blockingHit);
}

TEST(WaitTouchTask_CallsOnceEvenWhenTheCallTouchesAgain) {
    TouchScene scene;
    (void)scene.EmbodyBox();
    const ObjectHandle enemy = scene.Box(Far);
    scene.Frame();
    uint32 calls = 0;
    REQUIRE(WaitTouchTask::Start(scene.Running(), {}, [&](const HitResult&) noexcept {
        ++calls;
        if (calls < 3) {
            scene.Shift(enemy, Far);
            scene.Shift(enemy, -Far);
        }
    }));
    scene.Shift(enemy, -Far);
    CHECK(calls == 1);
}

TEST(WaitTouchTask_PicksWhoTouches) {
    TouchScene scene;
    (void)scene.EmbodyBox();
    AbilityTargetFilter pawns;
    pawns.requiredClass = ClassRef<Actor>::Of<Pawn>();
    AbilityTargetFilter others = pawns;
    others.reversed = true;
    AbilityTargetFilter unique;
    unique.unique = true;
    REQUIRE(scene.Wait({.filter = pawns, .once = false}, "pawn") &&
            scene.Wait({.filter = others, .once = false}, "other") &&
            scene.Wait({.filter = unique, .once = false}, "unique"));
    const ObjectHandle box = scene.Box(Far);
    scene.Frame();
    scene.Shift(box, -Far);
    CHECK(scene.Noted("other unique"));
    scene.Shift(box, Far);
    scene.Shift(box, -Far);
    CHECK(scene.Noted("other"));
    // 만들 때 이미 겹친 것도 새로 닿은 것이다. 캡슐은 Pawn의 응답으로 겹친다.
    REQUIRE(scene.TheWorld().SpawnActor<Character>());
    scene.Frame();
    CHECK(scene.Noted("pawn unique"));
}

TEST(WaitTouchTask_PicksWhatListens) {
    TouchScene scene;
    // 능력을 가진 Actor에는 몸이 없다.
    CHECK(scene.Wait({}, "none").Error() == ErrorCode::NotFound);
    CHECK(scene.Wait({.component = scene.component}, "wrong").Error() == ErrorCode::TypeMismatch);
    AbilityTargetFilter unknown;
    unknown.requiredClass = ClassRef<Actor>(UnknownClass);
    const ObjectHandle weapon = scene.Box(Vec3d());
    CHECK(scene.Wait({.component = weapon, .filter = unknown}, "unknown").Error() ==
          ErrorCode::NotFound);
    REQUIRE(scene.Wait({.component = weapon}, "weapon"));
    const ObjectHandle enemy = scene.Box(Far);
    scene.Frame();
    scene.Shift(enemy, -Far);
    CHECK(scene.Noted("weapon") && scene.TouchedBy(enemy));

    // 루트가 형상이 아니면 첫 형상이다.
    const ObjectHandle actor = scene.world.Spawn();
    REQUIRE(scene.TheWorld().AddComponent<SceneComponent>(actor));
    const auto shape = scene.TheWorld().AddComponent<BoxComponent>(actor);
    REQUIRE(shape);
    scene.Embody(actor);
    CHECK(scene.Wait({}, "part"));
    // 듣던 것이 사라져도 능력이 끝날 때까지 조용히 남는다.
    REQUIRE(scene.TheWorld().DestroyActor(actor));
    scene.Frame();
    CHECK(scene.Noted("") && scene.Running().End());
}

// --- 이동 모드 ---

TEST(WaitMovementModeTask_HearsChanges) {
    ModeScene scene;
    CharacterMovementComponent& movement = scene.Movement(scene.EmbodyCharacter());
    movement.SetMovementMode(MovementMode::Flying);
    REQUIRE(scene.Wait({}, "once") && scene.Wait({.once = false}, "any") &&
            scene.Wait({.mode = MovementMode::Falling, .once = false}, "falling"));
    CHECK(scene.Noted(""));
    movement.SetMovementMode(MovementMode::Flying);
    CHECK(scene.Noted(""));
    movement.SetMovementMode(MovementMode::Swimming);
    CHECK(scene.Noted("once any") && scene.Changed(MovementMode::Flying, MovementMode::Swimming));
    movement.SetMovementMode(MovementMode::Falling);
    CHECK(scene.Noted("any falling") &&
          scene.Changed(MovementMode::Swimming, MovementMode::Falling));
    movement.SetMovementMode(MovementMode::Custom, 1);
    CHECK(scene.Noted("any") && scene.last.nowCustom == 1);
    movement.SetMovementMode(MovementMode::Custom, 2);
    CHECK(scene.Noted("any") && scene.last.previousCustom == 1 && scene.last.nowCustom == 2);
    REQUIRE(scene.Running().End());
    movement.SetMovementMode(MovementMode::Falling);
    CHECK(scene.Noted(""));
}

// 들은 쪽이 또 바꾸면 마지막 모드를 한 번 알린다.
TEST(WaitMovementModeTask_TellsTheLastMode) {
    ModeScene scene;
    CharacterMovementComponent& movement = scene.Movement(scene.EmbodyCharacter());
    movement.SetMovementMode(MovementMode::Flying);
    REQUIRE(scene.Wait({.once = false}, "before"));
    REQUIRE(WaitMovementModeTask::Start(scene.Running(), {.mode = MovementMode::Falling},
                                        [&](const MovementModeChange&) noexcept {
                                            movement.SetMovementMode(MovementMode::Swimming);
                                        }));
    MovementModeChange after;
    uint32 told = 0;
    REQUIRE(WaitMovementModeTask::Start(scene.Running(), {.once = false},
                                        [&](const MovementModeChange& change) noexcept {
                                            after = change;
                                            ++told;
                                        }));
    movement.SetMovementMode(MovementMode::Falling);
    CHECK(scene.Noted("before before") &&
          scene.Changed(MovementMode::Falling, MovementMode::Swimming));
    CHECK(told == 1 && after.previous == MovementMode::Flying &&
          after.now == MovementMode::Swimming);
}

TEST(WaitMovementModeTask_NeedsACharacter) {
    ModeScene scene;
    CHECK(!scene.Wait({}, "none"));
    (void)scene.EmbodyBox();
    const auto task =
        WaitMovementModeTask::Start(scene.Running(), {}, [](const MovementModeChange&) noexcept {});
    CHECK(task.Error() == ErrorCode::NotFound);
}

// --- 속도 ---

TEST(WaitVelocityTask_LooksEachFrame) {
    VelocityScene scene;
    const Vec3d up(0.0, 0.0, 5.0);
    REQUIRE(scene.Wait({.direction = up, .minimumSpeed = 10.0}) == ErrorCode::None);
    REQUIRE(scene.Wait({.direction = up, .minimumSpeed = 10.0, .once = false}, "each") ==
            ErrorCode::None);
    scene.Move(Vec3d(500.0, 0.0, 10.0));
    scene.Frame();
    CHECK(scene.Noted(""));
    scene.Move(Vec3d(0.0, 0.0, 11.0));
    CHECK(scene.Noted(""));
    scene.Frame();
    CHECK(scene.Noted("fast each"));
    scene.Frame();
    CHECK(scene.Noted(""));
    scene.Move(Vec3d(0.0, 0.0, -11.0));
    scene.Frame();
    scene.Move(Vec3d(0.0, 0.0, 12.0));
    scene.Frame();
    CHECK(scene.Noted("each"));
    // 이미 그러면 바로 부른다.
    REQUIRE(scene.Wait({.direction = up}, "now") == ErrorCode::None);
    CHECK(scene.Noted("now"));
}

TEST(WaitVelocityTask_RefusesWhatNeverComes) {
    VelocityScene scene;
    CHECK(scene.Wait({}) == ErrorCode::InvalidArgument);
    const double nothing = platform::PlatformMath::QuietNaN<double>();
    CHECK(scene.Wait({.direction = Vec3d(nothing, 0.0, 0.0)}) == ErrorCode::InvalidArgument);
    CHECK(scene.Wait({.direction = Vec3d::Up(), .minimumSpeed = nothing}) ==
          ErrorCode::InvalidArgument);
    // 이동 컴포넌트가 사라지면 부르지 않고 끝난다.
    auto task =
        WaitVelocityTask::Start(scene.Running(), {.direction = Vec3d::Up()}, scene.Noting("fast"));
    REQUIRE(task);
    REQUIRE(scene.TheWorld().DestroyComponent(scene.movement));
    scene.Frame();
    scene.Frame();
    CHECK(task.Value()->IsFinished() && scene.Noted("") && scene.Running().IsActive());
    scene.Embody(scene.world.Spawn());
    CHECK(scene.Wait({.direction = Vec3d::Up()}) == ErrorCode::NotFound);
}

} // namespace ability_wait_body_task_tests_file

} // namespace rocks::test
