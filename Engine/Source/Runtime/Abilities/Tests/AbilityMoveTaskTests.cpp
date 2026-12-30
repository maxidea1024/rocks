#include "AbilityBodyTestSupport.h"

#include <Abilities/AbilityTargetData.h>
#include <Abilities/Tasks/MoveToLocationTask.h>
#include <Abilities/Tasks/WaitTouchTask.h>
#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <World/WorldTypes.h>

// 몸을 옮기고 Actor를 만드는 능력이다(Docs/Design/Abilities 7.2절).
namespace rocks::test {

namespace ability_move_task_tests_file {

namespace {

using ability_test::AbilityBodyScene;
using ability_test::TestAbility;
using ability_test::TestAbilityCall;

constexpr Vec3d Goal(100.0, 200.0, -50.0);
constexpr double Quarter = 0.25; // 초
constexpr double Tall = 500.0;
constexpr double WallHalf = 50.0;
// 겹친 깊이는 float로 잰다(cm).
constexpr double DepthTolerance = 0.05;

struct MoveScene : AbilityBodyScene {
    ErrorCode Move(const MoveToLocationTask::Options& options) noexcept {
        return MoveToLocationTask::Start(Running(), options,
                                         [this](bool arrived) noexcept {
                                             Note(arrived ? StringView("arrived")
                                                          : StringView("lost"));
                                         })
            .Error();
    }

    // 0에서 value로 곧게 가는 커브다.
    TangentCurve Curve(float value) noexcept {
        TangentCurve curve(world.system);
        if (!curve.TryAddKey(0.0f, 0.0f) || !curve.TryAddKey(1.0f, value)) {
            platform::Fatal("Test curve could not be made");
        }

        return curve;
    }
};

} // namespace

TEST(MoveToLocationTask_MovesEvenly) {
    MoveScene scene;
    const ObjectHandle actor = scene.OwnerOf(scene.EmbodyBox());
    REQUIRE(scene.Move({.location = Goal, .seconds = 1.0}) == ErrorCode::None);
    CHECK(scene.IsAt(actor, Vec3d()));
    scene.Frame(Quarter);
    CHECK(scene.IsAt(actor, Goal * 0.25));
    scene.Frame(Quarter);
    CHECK(scene.IsAt(actor, Goal * 0.5) && scene.Noted(""));
    scene.Frame(1.0);
    CHECK(scene.IsAt(actor, Goal) && scene.Noted("arrived"));
    scene.Frame();
    CHECK(scene.Noted(""));
    // 0초는 다음 프레임이다.
    REQUIRE(scene.Move({.location = Vec3d()}) == ErrorCode::None);
    CHECK(scene.IsAt(actor, Goal) && scene.Noted(""));
    scene.Frame();
    CHECK(scene.IsAt(actor, Vec3d()) && scene.Noted("arrived"));
}

TEST(MoveToLocationTask_FollowsCurves) {
    MoveScene scene;
    const ObjectHandle actor = scene.OwnerOf(scene.EmbodyBox());
    {
        // 시작한 뒤에는 커브를 쓰지 않는다.
        const TangentCurve twice = scene.Curve(2.0f);
        REQUIRE(scene.Move({.location = Goal,
                            .seconds = 1.0,
                            .curves = Span<const TangentCurve>(&twice, 1)}) == ErrorCode::None);
    }

    scene.Frame(Quarter);
    CHECK(scene.IsAt(actor, Goal * 0.5));
    // 끝은 커브와 상관없이 갈 곳이다.
    scene.Frame(1.0);
    CHECK(scene.IsAt(actor, Goal) && scene.Noted("arrived"));

    const TangentCurve axes[] = {scene.Curve(1.0f), scene.Curve(0.0f), scene.Curve(4.0f)};
    REQUIRE(scene.Move({.location = Vec3d(), .seconds = 1.0, .curves = axes}) == ErrorCode::None);
    scene.Frame(Quarter);
    CHECK(scene.IsAt(actor, Vec3d(Goal.x * 0.75, Goal.y, 0.0)));
    CHECK(scene.Move({.location = Goal, .curves = Span<const TangentCurve>(axes, 2)}) ==
          ErrorCode::InvalidArgument);
}

TEST(MoveToLocationTask_HoldsTheMovementMode) {
    MoveScene scene;
    const ObjectHandle actor = scene.EmbodyCharacter();
    CharacterMovementComponent& movement = scene.Movement(actor);
    movement.SetMovementMode(MovementMode::Flying);
    REQUIRE(scene.Move({.location = Goal, .seconds = 1.0}) == ErrorCode::None);
    CHECK(movement.GetMovementMode() == MovementMode::Custom);
    // 게임이 바꿔도 되돌린다.
    movement.SetMovementMode(MovementMode::Falling);
    scene.Frame(Quarter);
    CHECK(movement.GetMovementMode() == MovementMode::Custom);
    scene.Frame(1.0);
    CHECK(scene.Noted("arrived") && movement.GetMovementMode() == MovementMode::Falling);
    CHECK(scene.IsAt(actor, Goal));

    // 능력이 끝나도 돌려놓는다. 그때 다른 모드면 그대로 둔다.
    REQUIRE(scene.Move({.location = Vec3d(), .seconds = 1.0}) == ErrorCode::None);
    REQUIRE(scene.Running().Cancel());
    CHECK(movement.GetMovementMode() == MovementMode::Falling && scene.Noted(""));
    REQUIRE(scene.Started(scene.ability));
    REQUIRE(scene.Move({.location = Vec3d(), .seconds = 1.0}) == ErrorCode::None);
    movement.SetMovementMode(MovementMode::Flying);
    REQUIRE(scene.Running().End());
    CHECK(movement.GetMovementMode() == MovementMode::Flying);
}

// 돌려놓은 다음에 알리므로 함수가 정한 모드가 남고, 이어서 옮길 수 있다.
TEST(MoveToLocationTask_ReleasesTheModeBeforeItTells) {
    MoveScene scene;
    CharacterMovementComponent& movement = scene.Movement(scene.EmbodyCharacter());
    constexpr uint8 Climbing = 3;
    REQUIRE(MoveToLocationTask::Start(scene.Running(), {.location = Goal}, [&](bool) noexcept {
        CHECK(movement.GetMovementMode() == MovementMode::Falling);
        movement.SetMovementMode(MovementMode::Custom, Climbing);
    }));
    scene.Frame();
    CHECK(movement.GetMovementMode() == MovementMode::Custom &&
          movement.CustomMovementMode() == Climbing);

    movement.SetMovementMode(MovementMode::Flying);
    REQUIRE(MoveToLocationTask::Start(scene.Running(), {.location = Vec3d()}, [&](bool) noexcept {
        CHECK(scene.Move({.location = Goal, .seconds = 1.0}) == ErrorCode::None);
    }));
    scene.Frame();
    CHECK(movement.GetMovementMode() == MovementMode::Custom && scene.Noted(""));
    scene.Frame(1.0);
    CHECK(movement.GetMovementMode() == MovementMode::Falling && scene.Noted("arrived"));
}

// 커브가 끝나기 전에 이미 도착해 있어도 도착한 것이다.
TEST(MoveToLocationTask_ArrivesWhereItAlreadyIs) {
    MoveScene scene;
    const ObjectHandle actor = scene.OwnerOf(scene.EmbodyBox());
    TangentCurve early(scene.world.system);
    REQUIRE(early.TryAddKey(0.0f, 0.0f) && early.TryAddKey(0.5f, 1.0f) &&
            early.TryAddKey(1.0f, 1.0f));
    REQUIRE(scene.Move({.location = Goal,
                        .seconds = 1.0,
                        .curves = Span<const TangentCurve>(&early, 1)}) == ErrorCode::None);
    scene.Frame(0.75);
    CHECK(scene.IsAt(actor, Goal) && scene.Noted(""));
    scene.Frame(0.5);
    CHECK(scene.Noted("arrived"));
    REQUIRE(scene.Move({.location = Goal}) == ErrorCode::None);
    scene.Frame();
    CHECK(scene.Noted("arrived"));
}

TEST(MoveToLocationTask_LandsWhereThereIsRoom) {
    MoveScene scene;
    const ObjectHandle body = scene.EmbodyBox(CollisionResponse::Block);
    const ObjectHandle actor = scene.OwnerOf(body);
    const Vec3d wall(300.0, 0.0, 0.0);
    const Vec3d size(WallHalf, Tall, Tall);
    (void)scene.Box(wall, CollisionResponse::Block, size);
    // 벽 앞면에 조금 들어간 자리다.
    const double face = wall.x - WallHalf;
    REQUIRE(scene.Move({.location = Vec3d(face, 0.0, 0.0)}) == ErrorCode::None);
    scene.Frame();
    CHECK(scene.Noted("arrived"));
    const double x = scene.world.Get<Actor>(actor).ActorLocation().x;
    CHECK(x <= face - scene.BoxHalf + DepthTolerance && x > face - 2.0 * scene.BoxHalf);

    // 몸보다 좁은 틈에는 놓지 못한다.
    (void)scene.Box(Vec3d(face - scene.BoxHalf - WallHalf, 0.0, 0.0), CollisionResponse::Block,
                    size);
    REQUIRE(scene.Move({.location = Vec3d(face - 0.7 * scene.BoxHalf, 0.0, 0.0)}) ==
            ErrorCode::None);
    scene.Frame();
    CHECK(scene.Noted("lost"));
}

TEST(MoveToLocationTask_TellsWhenTheBodyIsLost) {
    MoveScene scene;
    const double nothing = platform::PlatformMath::QuietNaN<double>();
    CHECK(scene.Move({.location = Vec3d(nothing, 0.0, 0.0)}) == ErrorCode::InvalidArgument);
    CHECK(scene.Move({.location = Goal, .seconds = -1.0}) == ErrorCode::InvalidArgument);
    CHECK(scene.Move({.location = Goal, .seconds = nothing}) == ErrorCode::InvalidArgument);
    // 능력을 가진 Actor에는 루트가 없다.
    CHECK(scene.Move({.location = Goal}) == ErrorCode::NotFound);

    const ObjectHandle first = scene.OwnerOf(scene.EmbodyBox());
    REQUIRE(scene.Move({.location = Goal, .seconds = 1.0}) == ErrorCode::None);
    const ObjectHandle second = scene.OwnerOf(scene.EmbodyBox());
    scene.Frame();
    CHECK(scene.Noted("lost") && scene.IsAt(first, Vec3d()) && scene.IsAt(second, Vec3d()));
    REQUIRE(scene.Move({.location = Goal, .seconds = 1.0}) == ErrorCode::None);
    REQUIRE(scene.TheWorld().DestroyActor(second));
    scene.Frame();
    CHECK(scene.Noted("lost"));
}

// 옮기며 닿은 것을 들은 쪽이 능력을 끝낸다.
TEST(MoveToLocationTask_StopsWhenTheAbilityEndsOnTheWay) {
    MoveScene scene;
    const ObjectHandle actor = scene.OwnerOf(scene.EmbodyBox());
    (void)scene.Box(Goal * 0.5);
    REQUIRE(WaitTouchTask::Start(scene.Running(), {},
                                 [&](const HitResult&) noexcept { CHECK(scene.Running().End()); }));
    REQUIRE(scene.Move({.location = Goal, .seconds = 1.0}) == ErrorCode::None);
    scene.Frame(0.5);
    CHECK(!scene.Running().IsActive() && scene.Noted(""));
    scene.Frame(1.0);
    CHECK(scene.IsAt(actor, Goal * 0.5));
}

// --- Actor 만들기 ---

TEST(AbilitySpawnActor_PreparesBeforeItStarts) {
    MoveScene scene;
    World& world = scene.TheWorld();
    const ObjectHandle avatar = scene.EmbodyCharacter();
    const Transform at(Quatd::Identity(), Goal, Vec3d::One());
    ObjectHandle prepared;
    const auto spawned = scene.Running().SpawnActor(
        ClassRef<Actor>::Of<Character>(), at, [&](ObjectHandle actor) noexcept {
            prepared = actor;
            const auto state = world.GetActorState(actor);
            CHECK(state && state.Value() == ActorState::Constructed);
            return Result<void>::Success();
        });
    REQUIRE(spawned);
    CHECK(spawned.Value() == prepared && scene.IsAt(prepared, Goal));
    CHECK(scene.world.Get<Actor>(prepared).Owner() == scene.Abilities().OwnerActor());
    CHECK(scene.world.Get<Actor>(prepared).Instigator() == avatar);
    CHECK(world.GetActorState(prepared).Value() == ActorState::Initialized);

    // 준비하지 못하면 남기지 않는다.
    const auto failed = scene.Running().SpawnActor(
        ClassRef<Actor>::Of<Character>(), at, [&](ObjectHandle actor) noexcept {
            prepared = actor;
            return Result<void>::Failure(ErrorCode::NotFound);
        });
    CHECK(failed.Error() == ErrorCode::NotFound && world.IsDestroyRequested(prepared));
    // 만든 것은 능력이 끝나도 남는다.
    REQUIRE(scene.Running().End());
    scene.Frame();
    CHECK(!world.IsDestroyRequested(spawned.Value()) && world.GetActorState(spawned.Value()));
}

TEST(AbilitySpawnActor_OnlyWhileItRuns) {
    MoveScene scene;
    (void)scene.EmbodyBox();
    TestAbility& ability = scene.Running();
    const ClassRef<Actor> type = ClassRef<Actor>::Of<Character>();
    const Transform at = Transform::Identity();
    CHECK(ability.SpawnActor({}, at).Error() == ErrorCode::InvalidArgument);
    CHECK(ability.SpawnActor(ClassRef<Actor>(TypeId{Guid{5, 6}}), at).Error() ==
          ErrorCode::NotFound);
    CHECK(ability.SpawnActor(ClassRef<Actor>(TypeIdOf<BoxComponent>()), at).Error() ==
          ErrorCode::InvalidArgument);
    // OnEnd 안에서는 만들 수 있다.
    bool spawnedAtEnd = false;
    scene.OnCall([&](TestAbilityCall call, TestAbility& ending) noexcept {
        if (call == TestAbilityCall::End) {
            spawnedAtEnd = ending.SpawnActor(type, at).IsOk();
        }
    });
    REQUIRE(ability.End());
    CHECK(spawnedAtEnd && ability.SpawnActor(type, at).Error() == ErrorCode::NotReady);
    scene.probe.hook.Reset();
}

// 능력을 가진 Actor가 사라지며 끝나는 능력도 OnEnd에서 만든다.
TEST(AbilitySpawnActor_WorksWhileTheOwnerLeaves) {
    MoveScene scene;
    World& world = scene.TheWorld();
    ObjectHandle spawned;
    scene.OnCall([&](TestAbilityCall call, TestAbility& ending) noexcept {
        if (call == TestAbilityCall::End) {
            const auto actor =
                ending.SpawnActor(ClassRef<Actor>::Of<Character>(), Transform::Identity());
            CHECK(actor);
            spawned = actor ? actor.Value() : ObjectHandle{};
        }
    });
    REQUIRE(world.DestroyActor(scene.Abilities().GetOwner()));
    scene.Frame();
    REQUIRE(!spawned.IsNull() && world.GetActorState(spawned));
    CHECK(scene.world.Get<Actor>(spawned).Owner().IsNull());
    scene.probe.hook.Reset();
}

TEST(AbilityTargetData_TellsTheChosenPlace) {
    MoveScene scene;
    AbilityTargetData data(scene.TheWorld());
    HitResult hit;
    hit.location = Goal;
    hit.impactPoint = Vec3d();
    const ObjectHandle actor = scene.world.Spawn();
    REQUIRE(data.AddHit(hit) && data.AddLocation(Vec3d(), Goal * 2.0) &&
            data.AddActors(Span<const ObjectHandle>(&actor, 1), Optional<Vec3d>(Goal)));
    CHECK(data.TargetLocation(0).Value() == Goal && data.TargetLocation(1).Value() == Goal * 2.0);
    CHECK(!data.TargetLocation(2).HasValue() && !data.TargetLocation(3).HasValue());
}

} // namespace ability_move_task_tests_file

} // namespace rocks::test
