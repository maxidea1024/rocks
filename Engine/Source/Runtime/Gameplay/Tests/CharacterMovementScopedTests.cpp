#include "CharacterMovementTestSupport.h"

#include <Base/InitializerList.h>

// 캐릭터 이동의 묶은 이동 갱신 시험이다(Docs/Design/PhysicsModule 11.3.7절·11.3.8절, EngineRuntime
// 35.10절 3): 실패한 계단 오르기는 RevertMove라 오르던 자리의 겹침·hit 알림이 없고 바깥
// PerformMovement 범위의 hit만 남는다. enableScopedMovementUpdates가 참이면 한 Tick의 hit 알림이
// PerformMovement 끝(끝 자리)에 나고, 거짓이면 이동마다 그 자리에서 난다.
using namespace rocks;
namespace gameplay_character_movement_scoped_tests_file {

using namespace character_movement_test_support;

namespace {

// 벽 앞면 x와 반폭이다(벽은 x 200..1200).
constexpr double WallFrontX = 200.0;
constexpr double WallHalf = 500.0;
// maxStepHeight(45)보다 높아 오를 수 없는 벽 높이다.
constexpr double TooHighStep = 47.0;
// 계단으로 보지 않는 높은 벽 높이다(capsule 원통 옆면에 닿는다).
constexpr double TallWall = 400.0;
constexpr int ApproachFrames = 60;
constexpr int PressFrames = 10;
// 서 있는 capsule 머리(StandHeight + 반 높이 ≈ 178) 위에 있어, 계단을 오르려 들린 capsule(≈ +43)만
// 닿는 겹침 상자다(x 110..190 — 벽 앞에 선 capsule x 132..200과 겹친다).
constexpr double TriggerBottom = 185.0;
constexpr double TriggerHalfHeight = 10.0;
constexpr double TriggerHalfX = 40.0;
constexpr double TriggerCenterX = 150.0;
constexpr double ContactTolerance = 1.5;
// x·y 45도 방향 단위 입력의 성분(1/√2)이다.
constexpr double DiagonalComponent = 0.70710678118654752;

// 캐릭터 root capsule handle이다.
ObjectHandle RootCapsule(World& world, ObjectHandle character) noexcept {
    auto root =
        world.With<Actor>(character, [](Actor& actor) noexcept { return actor.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

// 벽과의 막는 hit 알림 수와, mark번째(0부터) 알림 때의 capsule 자리다.
struct WallHits {
    World* world = nullptr;
    ObjectHandle wall;
    int hits = 0;
    int mark = -1;
    Vec3d markedAt;
};

bool WatchWallHits(World& world, ObjectHandle capsule, ObjectHandle wall,
                   WallHits* record) noexcept {
    record->world = &world;
    record->wall = wall;
    auto watched =
        world.With<PrimitiveComponent>(capsule, [record](PrimitiveComponent& primitive) noexcept {
            return primitive.componentHit
                .TryAddLambda([record](WeakObjectRef<PrimitiveComponent> self, WeakObjectRef<Actor>,
                                       WeakObjectRef<PrimitiveComponent> other, Vec3d,
                                       const HitResult&) noexcept {
                    if (other.Handle() != record->wall) {
                        return;
                    }

                    if (record->hits == record->mark) {
                        auto at = record->world->With<SceneComponent>(
                            self.Handle(),
                            [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
                        if (at) {
                            record->markedAt = at.Value();
                        }
                    }

                    ++record->hits;
                })
                .IsOk();
        });
    return watched && watched.Value();
}

// 겹침 상자의 시작·끝 알림 수다.
struct TriggerOverlaps {
    int begins = 0;
    int ends = 0;
};

bool WatchTrigger(World& world, ObjectHandle trigger, TriggerOverlaps* record) noexcept {
    auto watched =
        world.With<PrimitiveComponent>(trigger, [record](PrimitiveComponent& primitive) noexcept {
            return primitive.componentOverlapBegan
                       .TryAddLambda([record](WeakObjectRef<PrimitiveComponent>,
                                              WeakObjectRef<Actor>,
                                              WeakObjectRef<PrimitiveComponent>, bool,
                                              const HitResult&) noexcept { ++record->begins; })
                       .IsOk() &&
                   primitive.componentOverlapEnded
                       .TryAddLambda(
                           [record](WeakObjectRef<PrimitiveComponent>, WeakObjectRef<Actor>,
                                    WeakObjectRef<PrimitiveComponent>) noexcept { ++record->ends; })
                       .IsOk();
        });
    return watched && watched.Value();
}

} // namespace

// 35.10절 3(PhysicsModule 11.3.7절): 오를 수 없는 벽에 붙어 계단 오르기가 매번 실패해도, 오르려
// 들린 capsule만 닿는 겹침 상자의 알림이 없다(RevertMove). 벽 hit는 프레임마다 걷기 이동의
// 하나만이다 — 실패한 오르기의 앞으로 sweep hit는 StepUp 범위 몫이라 사라지고 바깥 PerformMovement
// 범위 몫은 남는다.
TEST(CharacterMovement_FailedStepUpLeavesNoNotifications) {
    Fixture fixture(true);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(!fixture.Floor().IsNull());
    const ObjectHandle wall = fixture.Block(Vec3d(WallFrontX + WallHalf, 0.0, TooHighStep * 0.5),
                                            Vec3d(WallHalf, WallHalf, TooHighStep * 0.5));
    const ObjectHandle trigger =
        fixture.Block(Vec3d(TriggerCenterX, 0.0, TriggerBottom + TriggerHalfHeight),
                      Vec3d(TriggerHalfX, WallHalf, TriggerHalfHeight));
    REQUIRE(!wall.IsNull() && !trigger.IsNull());
    REQUIRE(world.With<BoxComponent>(trigger, [](BoxComponent& box) noexcept {
        return box.SetCollisionResponseToAllChannels(CollisionResponse::Overlap);
    }));
    TriggerOverlaps overlaps;
    REQUIRE(WatchTrigger(world, trigger, &overlaps));
    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
    WallHits hits;
    REQUIRE(WatchWallHits(world, RootCapsule(world, character), wall, &hits));
    for (int frame = 0; frame < ApproachFrames; ++frame) {
        Push(world, character, Vec3d(1.0, 0.0, 0.0));
        fixture.Frames(1);
    }

    const Vec3d at = LocationOf(world, character);
    REQUIRE(Near(at.x, WallFrontX - Character::DefaultCapsuleRadius, ContactTolerance));
    CHECK(Near(at.z, StandHeight, HeightTolerance));
    REQUIRE(hits.hits > 0);

    const int before = hits.hits;
    for (int frame = 0; frame < PressFrames; ++frame) {
        Push(world, character, Vec3d(1.0, 0.0, 0.0));
        fixture.Frames(1);
    }

    CHECK(hits.hits - before == PressFrames);
    CHECK(overlaps.begins == 0);
    CHECK(overlaps.ends == 0);
    CHECK(Near(LocationOf(world, character).z, StandHeight, HeightTolerance));
}

// PhysicsModule 11.3.7절: 높은 벽에 비스듬히 붙어 미끄러지면 enableScopedMovementUpdates(기본 참)는
// 벽 hit 알림이 PerformMovement 끝에 나 그때 capsule은 이미 미끄러진 끝 자리다. 거짓이면 걷기
// 이동의 hit가 그 자리에서 나고, 그 뒤 미끄러진 만큼 끝 자리가 앞선다.
TEST(CharacterMovement_ScopedUpdatesDeferHitsToMoveEnd) {
    for (const bool scoped : {true, false}) {
        Fixture fixture(true);
        REQUIRE(fixture.Start());
        World& world = fixture.Current();
        REQUIRE(!fixture.Floor().IsNull());
        const ObjectHandle wall = fixture.Block(Vec3d(WallFrontX + WallHalf, 0.0, TallWall * 0.5),
                                                Vec3d(WallHalf, WallHalf, TallWall * 0.5));
        REQUIRE(!wall.IsNull());
        ObjectHandle character;
        ObjectHandle movement;
        REQUIRE(fixture.SpawnCharacter(Vec3d(0.0, 0.0, StandHeight), character, movement));
        REQUIRE(WithMovement(world, movement, [scoped](CharacterMovementComponent& value) noexcept {
            CHECK(value.Settings().enableScopedMovementUpdates);
            CharacterMovementSettings settings = value.Settings();
            settings.enableScopedMovementUpdates = scoped;
            CHECK(value.SetSettings(settings));
        }));
        WallHits hits;
        REQUIRE(WatchWallHits(world, RootCapsule(world, character), wall, &hits));
        const Vec3d diagonal(DiagonalComponent, DiagonalComponent, 0.0);
        for (int frame = 0; frame < ApproachFrames; ++frame) {
            Push(world, character, diagonal);
            fixture.Frames(1);
        }

        REQUIRE(hits.hits > 0);
        // 다음 한 프레임의 첫 벽 hit 알림 자리를 본다(미끄러짐 sweep도 벽에 닿을 수 있어 수는
        // 정하지 않는다).
        hits.mark = hits.hits;
        Push(world, character, diagonal);
        fixture.Frames(1);
        REQUIRE(hits.hits > hits.mark);
        const Vec3d end = LocationOf(world, character);
        CHECK(Near(end.x, WallFrontX - Character::DefaultCapsuleRadius, ContactTolerance));
        if (scoped) {
            CHECK(Near(hits.markedAt.y, end.y));
        } else {
            CHECK(hits.markedAt.y < end.y - ContactTolerance);
        }
    }
}

} // namespace gameplay_character_movement_scoped_tests_file
