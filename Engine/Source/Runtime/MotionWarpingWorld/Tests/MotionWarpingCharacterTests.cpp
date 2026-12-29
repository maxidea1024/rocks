#include "WarpCharacterScene.h"
#include "WarpWarningLog.h"

#include <Base/InitializerList.h>

// 캐릭터 이동이 옮기는 구간의 시험이다(Docs/Design/MotionWarping 4.1, 4.7절).
namespace rocks::test {
namespace motion_warping_character_tests_file {

using namespace motion_warping_fixture;

constexpr double FeetToCenter = Character::DefaultCapsuleHalfHeight;

void KeepSettings(MotionWarpEventSettings&) noexcept {
}

void MatchHeight(MotionWarpEventSettings& settings) noexcept {
    settings.ignoreHeight = false;
}

bool NearFlat(const Vec3d& left, const Vec3d& right, double tolerance) noexcept {
    return movement::Near(left.x, right.x, tolerance) && movement::Near(left.y, right.y, tolerance);
}

// 이동 모드마다 발이 목표에 놓이고 Actor가 목표의 방향을 본다. 메시의 −90도와 캡슐의 높이는
// 계산이 넣는다. 걷기와 떨어짐은 높이를 쓰지 않는다.
TEST(MotionWarpingCharacter_MovementModes) {
    struct Case {
        MovementMode mode;
        bool usesHeight;
    };

    constexpr double GoalYaw = 40.0;
    for (const Case& test :
         {Case{MovementMode::Walking, false}, Case{MovementMode::Falling, false},
          Case{MovementMode::Flying, true}, Case{MovementMode::Swimming, true}}) {
        WarpCharacterScene scene(true);
        WarpCharacter character;
        const bool onFloor = test.mode == MovementMode::Walking;
        REQUIRE(scene.isReady && (!onFloor || !scene.fixture.Floor().IsNull()) &&
                scene.Add(character, Vec3d(0.0, 0.0, HighAbove), onFloor));
        if (test.mode == MovementMode::Swimming) {
            movement::VolumeDesc pool;
            pool.center = Vec3d(0.0, 0.0, HighAbove);
            pool.halfExtent = Vec3d(1000.0, 1000.0, 1000.0);
            pool.water = true;
            REQUIRE(!movement::SpawnVolume(scene.Current(), pool).IsNull());
        }

        scene.fixture.Frames(2);
        if (test.mode == MovementMode::Flying) {
            CHECK(movement::WithMovement(scene.Current(), character.movement,
                                         [](CharacterMovementComponent& value) noexcept {
                                             value.SetMovementMode(MovementMode::Flying);
                                         }));
        }

        REQUIRE(movement::ModeOf(scene.Current(), character.movement) == test.mode);
        const Vec3d start = scene.Location(character);
        const Vec3d goal(170.0, 60.0, start.z - FeetToCenter + 90.0);
        REQUIRE(scene.SetTarget(character, goal, GoalYaw));
        REQUIRE(test.usesHeight ? scene.Play(character, MatchHeight)
                                : scene.Play(character, KeepSettings));
        scene.fixture.Frames(FramesPastEnd);
        CHECK(movement::ModeOf(scene.Current(), character.movement) == test.mode);
        const Vec3d reached = scene.Location(character);
        CHECK(NearFlat(reached, goal, CharacterTolerance) &&
              movement::Near(scene.Yaw(character), GoalYaw, CharacterTolerance));
        if (test.usesHeight) {
            CHECK(movement::Near(reached.z, goal.z + FeetToCenter, CharacterTolerance));
        } else if (onFloor) {
            CHECK(movement::Near(reached.z, start.z, movement::HeightTolerance));
        } else {
            CHECK(reached.z < start.z);
        }
    }
}

// 높이를 쓰지 않는 이동으로 높이가 다른 목표를 지나면 구간마다 한 번 경고한다.
TEST(MotionWarpingCharacter_MissedHeight) {
    for (const double height : {0.0, 80.0}) {
        WarpWarningLog log;
        WarpCharacterScene scene(true);
        WarpCharacter character;
        REQUIRE(log.ready && scene.isReady && !scene.fixture.Floor().IsNull() &&
                scene.Add(character, Vec3d(), true));
        scene.fixture.Frames(2);
        const Vec3d goal(170.0, 0.0, height + scene.Location(character).z - FeetToCenter);
        REQUIRE(scene.SetTarget(character, goal, 0.0) && scene.Play(character, MatchHeight));
        scene.fixture.Frames(FramesPastEnd);
        CHECK(NearFlat(scene.Location(character), goal, CharacterTolerance));
        CHECK(log.Count("away from the height of its target") == (height == 0.0 ? 0u : 1u));
    }
}

// 벽에 막혔다가 풀리면 남은 거리를 남은 구간에 나눠 옮긴다.
TEST(MotionWarpingCharacter_BlockedByWall) {
    constexpr double WallFace = 80.0;
    constexpr int BlockedFrames = 30;
    WarpCharacterScene scene(true);
    WarpCharacter character;
    REQUIRE(scene.isReady && !scene.fixture.Floor().IsNull() &&
            scene.Add(character, Vec3d(), true));
    const ObjectHandle wall =
        scene.fixture.Block(Vec3d(WallFace + 50.0, 0.0, 500.0), Vec3d(50.0, 2000.0, 500.0));
    REQUIRE(!wall.IsNull());
    scene.fixture.Frames(2);
    const Vec3d goal(200.0, 0.0, 0.0);
    REQUIRE(scene.SetTarget(character, goal, 0.0) && scene.Play(character, KeepSettings));
    scene.fixture.Frames(BlockedFrames);
    const double blocked = scene.Location(character).x;
    CHECK(blocked < WallFace - static_cast<double>(Character::DefaultCapsuleRadius) + 1.0);
    REQUIRE(scene.Current().DestroyComponent(wall));
    // 한 번에 옮기지 않는다.
    double largest = 0.0;
    double previous = blocked;
    for (int frame = BlockedFrames; frame < FramesPastEnd; ++frame) {
        scene.fixture.Frames(1);
        const double now = scene.Location(character).x;
        largest = math::Max(largest, now - previous);
        previous = now;
    }

    CHECK(NearFlat(scene.Location(character), goal, CharacterTolerance));
    CHECK(largest < (goal.x - blocked) * 0.25);
}

// 회전만 맞추는 구간에는 캐릭터의 이동 배율이 곱해지고, 이동을 맞추는 구간의 거리는 목표가
// 정한다.
TEST(MotionWarpingCharacter_TranslationScale) {
    constexpr double Scale = 0.5;
    for (const bool warpsTranslation : {false, true}) {
        WarpCharacterScene scene(true);
        WarpCharacter character;
        REQUIRE(scene.isReady && !scene.fixture.Floor().IsNull() &&
                scene.Add(character, Vec3d(), true));
        scene.fixture.Frames(2);
        REQUIRE(scene.Current().With<Character>(character.actor, [&](Character& value) noexcept {
            CHECK(value.SetRootMotionTranslationScale(Scale).IsOk());
        }));
        const Vec3d goal(170.0, 0.0, 0.0);
        REQUIRE(scene.SetTarget(character, goal, 0.0) &&
                scene.Play(character, [&](MotionWarpEventSettings& settings) noexcept {
                    settings.warpTranslation = warpsTranslation;
                }));
        scene.fixture.Frames(FramesPastEnd);
        const Vec3d scaled(static_cast<double>(AnimationSpeed * CharacterWindowEnd) * Scale, 0.0,
                           0.0);
        CHECK(NearFlat(scene.Location(character), warpsTranslation ? goal : scaled,
                       CharacterTolerance));
    }
}

// 걸어가는 상대의 앞에 선다. 상대가 나중에 만들어졌어도 그 프레임에 옮긴 자리를 쓴다. 상대의
// 이동 컴포넌트가 목표를 옮긴다.
TEST(MotionWarpingCharacter_MovingOpponent) {
    WarpCharacterScene scene(true);
    WarpCharacter character;
    WarpCharacter opponent;
    REQUIRE(scene.isReady && !scene.fixture.Floor().IsNull() &&
            scene.Add(character, Vec3d(), true) &&
            scene.Add(opponent, Vec3d(400.0, 0.0, 0.0), true));
    ObjectHandle opponentRoot;
    REQUIRE(scene.Current().With<Actor>(opponent.actor, [&](const Actor& actor) noexcept {
        opponentRoot = actor.RootComponent();
    }));
    const Vec3d ahead(100.0, 0.0, 0.0);
    REQUIRE(scene.Warping(character, [&](MotionWarpingComponent& c) noexcept {
        CHECK(scene.notices.Attach(c));
        MotionWarpTarget target;
        target.name = scene.N("Goal");
        target.component = WeakObjectRef<SceneComponent>(opponentRoot);
        target.follows = true;
        // 주인을 향하는 쪽으로 1m다.
        target.offsetSpace = MotionWarpOffsetSpace::TowardOwner;
        target.locationOffset = ahead;
        CHECK(c.SetTarget(target).IsOk());
    }));
    scene.fixture.Frames(2);
    REQUIRE(scene.Play(character, KeepSettings));
    Vec3d before;
    for (int frame = 0; frame < FramesPastEnd && scene.notices.Count('E') == 0; ++frame) {
        before = scene.Location(opponent);
        movement::Push(scene.Current(), opponent.actor, Vec3d(0.0, 1.0, 0.0));
        scene.fixture.Frames(1);
    }

    REQUIRE(scene.notices.EndsWith(MotionWarpWindowEnd::Reached));
    const Vec3d now = scene.Location(opponent);
    // 한 프레임 늦은 자리와 가릴 만큼 빠르다.
    CHECK((now - before).Length() > 1.0);
    CHECK(NearFlat(scene.Location(character), now - ahead, CharacterTolerance));
}

// 이동 컴포넌트의 Tick을 끄면 메시가 가진 움직임을 아무도 가져가지 않는다. 구간은 재생의 자리에
// 맞춰 끝난다.
TEST(MotionWarpingCharacter_MovementNotTicking) {
    WarpCharacterScene scene(true);
    WarpCharacter character;
    REQUIRE(scene.isReady && !scene.fixture.Floor().IsNull() &&
            scene.Add(character, Vec3d(), true));
    scene.fixture.Frames(2);
    REQUIRE(scene.Warping(
        character, [&](MotionWarpingComponent& c) noexcept { CHECK(scene.notices.Attach(c)); }));
    REQUIRE(scene.SetTarget(character, Vec3d(170.0, 0.0, 0.0), 0.0) &&
            scene.Play(character, KeepSettings));
    scene.fixture.Frames(30);
    const auto setTicking = [&](bool isTicking) noexcept {
        CHECK(movement::WithMovement(scene.Current(), character.movement,
                                     [&](CharacterMovementComponent& value) noexcept {
                                         CHECK(value.SetTickEnabled(isTicking).IsOk());
                                     }));
    };
    setTicking(false);
    scene.fixture.Frames(5);
    CHECK(scene.notices.Count('B') == 1 && scene.notices.Count('E') == 0);
    scene.fixture.Frames(FramesPastEnd - 35);
    CHECK(scene.notices.Count('B') == 1 && scene.notices.Count('E') == 1 &&
          scene.notices.EndsWith(MotionWarpWindowEnd::Left));

    // 다시 켜면 다음 재생은 평소와 같다.
    setTicking(true);
    REQUIRE(scene.Play(character, KeepSettings));
    scene.fixture.Frames(FramesPastEnd);
    CHECK(scene.notices.EndsWith(MotionWarpWindowEnd::Reached) &&
          NearFlat(scene.Location(character), Vec3d(170.0, 0.0, 0.0), CharacterTolerance));
}

// 이동이 멈춘 캐릭터는 움직임을 버린다. 구간은 지나간 시간에 맞춰 끝난다.
TEST(MotionWarpingCharacter_StoppedMovement) {
    WarpCharacterScene scene(true);
    WarpCharacter character;
    REQUIRE(scene.isReady && !scene.fixture.Floor().IsNull() &&
            scene.Add(character, Vec3d(), true));
    scene.fixture.Frames(2);
    REQUIRE(scene.Warping(
        character, [&](MotionWarpingComponent& c) noexcept { CHECK(scene.notices.Attach(c)); }));
    REQUIRE(scene.SetTarget(character, Vec3d(170.0, 0.0, 0.0), 0.0) &&
            scene.Play(character, KeepSettings));
    scene.fixture.Frames(30);
    CHECK(movement::WithMovement(scene.Current(), character.movement,
                                 [](CharacterMovementComponent& value) noexcept {
                                     value.SetMovementMode(MovementMode::None);
                                 }));
    const Vec3d stopped = scene.Location(character);
    scene.fixture.Frames(FramesPastEnd - 30);
    CHECK(NearFlat(scene.Location(character), stopped, 1.0e-6));
    CHECK(scene.notices.Count('B') == 1 && scene.notices.Count('E') == 1 &&
          scene.notices.EndsWith(MotionWarpWindowEnd::Reached));
}

} // namespace motion_warping_character_tests_file
} // namespace rocks::test
