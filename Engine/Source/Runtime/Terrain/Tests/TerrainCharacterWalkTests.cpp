#include "../../Gameplay/Tests/CharacterMovementTestSupport.h"

// 지형 위 캐릭터 시험이다(Docs/Design/Terrain 1.1절 5·12.1절 "충돌" TN3e — Gameplay
// CharacterMovement는 시험 의존만): 게임 World에서 캐릭터가 지형 충돌 위에 서고 걸으며(바닥 높이 =
// 지형 충돌 질의 높이 + 선 높이), 구멍 칸 위로 걸어 들어가면 떨어져 지형 아래로 내려간다.
#include <Collision/BodyMaterial.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Move.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/Physics/HeightfieldData.h>

using namespace rocks;

namespace terrain_character_walk_tests_file {

using namespace character_movement_test_support;

// 지형 component 한 변 quad 수다(subsection 7 하나).
constexpr int32 WalkQuads = 7;
// 지형 root scale이다(quad 하나 = 1 m — 높이도 같은 배율).
constexpr double WalkRootScale = 100.0;
// 지형 root 위치다(지형 가운데가 world 원점).
constexpr double WalkRootOffset = -WalkQuads * WalkRootScale * 0.5;
// 지형 표면 로컬 높이(quad)와 표본 값 단위다(2.1절 — 1/128).
constexpr int32 WalkSurfaceQuads = 2;
constexpr int32 WalkUnitsPerQuad = 128;
constexpr double WalkSurfaceZ = WalkSurfaceQuads * WalkRootScale;
// 구멍 칸 범위다(가운데 3×3 칸 — world [−150, 150]², capsule 반지름 34보다 넉넉하다).
constexpr int32 WalkHoleFirst = 2;
constexpr int32 WalkHoleLast = 4;
constexpr uint64 WalkGuidHigh = 0x57414c4b54455252ull;
// 시작 자리(구멍 왼쪽 단단한 칸)와 놓는 여유 높이다.
constexpr double WalkStartX = -250.0;
constexpr double WalkSpawnClearance = 5.0;
// 서는 데·걷는 데·떨어지는 데 쓰는 frame 수다.
constexpr int32 WalkSettleFrames = 30;
constexpr int32 WalkMaxWalkFrames = 180;
// 떨어지는 1초(60 frame)면 정지에서 ½ · 980 · 1² ≈ 490 cm 내려간다.
constexpr int32 WalkFallFrames = 60;
// 떨어진 뒤 지형 표면보다 이만큼 아래여야 한다(capsule 높이 하나).
constexpr double WalkFallDepth = Character::DefaultCapsuleHalfHeight * 2.0;
// 걷는 동안 단단한 칸 위에서 높이를 재는 x 범위 끝이다(구멍 가장자리 −150 앞).
constexpr double WalkSolidLimitX = -150.0 - Character::DefaultCapsuleRadius;

bool WalkHoleCell(int32 x, int32 y) noexcept {
    return x >= WalkHoleFirst && x <= WalkHoleLast && y >= WalkHoleFirst && y <= WalkHoleLast;
}

// 평평한 지형 충돌 데이터다(높이 WalkSurfaceQuads, 가운데 3×3 칸이 구멍, 재질은 엔진 기본).
TerrainCollisionData WalkData(Allocator& allocator) noexcept {
    TerrainCollisionData data(allocator);
    data.collisionSizeQuads = WalkQuads;
    data.collisionScale = 1.0f;
    data.cachedLocalBox = Box<double>(Vec3d(0.0, 0.0, WalkSurfaceQuads - 1.0),
                                      Vec3d(WalkQuads, WalkQuads, WalkSurfaceQuads + 1.0));
    const usize side = static_cast<usize>(WalkQuads) + 1;
    for (usize vertex = 0; vertex < side * side; ++vertex) {
        (void)data.heights.TryPushBack(
            static_cast<uint16>(HeightfieldZeroHeight + WalkSurfaceQuads * WalkUnitsPerQuad));
    }

    for (int32 y = 0; y < WalkQuads; ++y) {
        for (int32 x = 0; x < WalkQuads; ++x) {
            (void)data.cellMaterials.TryPushBack(WalkHoleCell(x, y) ? HeightfieldHoleMaterial : 0);
        }
    }

    (void)data.materials.TryPushBack(BodyMaterial{});
    return data;
}

// 지형(주인 Terrain, 크기 7, 가운데가 원점)과 충돌 component 하나를 놓고 데이터를 넣는다.
ObjectHandle WalkSpawnTerrain(World& world, Allocator& allocator) noexcept {
    auto spawned = world.SpawnActorDeferred<Terrain>();
    if (!spawned) {
        return {};
    }

    const ObjectHandle actor = spawned.Value();
    auto root = world.With<TerrainProxy>(actor, [](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = Guid{WalkGuidHigh, 1};
        proxy.componentSizeQuads = WalkQuads;
        proxy.subsectionSizeQuads = WalkQuads;
        proxy.numSubsections = 1;
        return proxy.SceneRootHandle();
    });
    if (!root || !world.With<SceneComponent>(root.Value(), [](SceneComponent& scene) noexcept {
            return scene.SetRelativeTransform(
                Transform(Quatd::Identity(), Vec3d(WalkRootOffset, WalkRootOffset, 0.0),
                          Vec3d(WalkRootScale, WalkRootScale, WalkRootScale)));
        })) {
        return {};
    }

    auto added = world.AddComponent<TerrainCollisionComponent>(actor);
    if (!added) {
        return {};
    }

    const IntVec2 base{0, 0};
    if (!world.With<TerrainCollisionComponent>(
            added.Value(), [&](TerrainCollisionComponent& value) noexcept {
                value.sectionBase = base;
                return value.SetRelativeTransform(Transform(
                    Quatd::Identity(),
                    TerrainComponent::ExpectedRelativeLocation(base, IntVec2{0, 0}), Vec3d::One()));
            })) {
        return {};
    }

    if (!world.FinishSpawning(actor)) {
        return {};
    }

    auto set = world.With<TerrainCollisionComponent>(
        added.Value(), [&](TerrainCollisionComponent& value) noexcept {
            return value.SetCollisionData(WalkData(allocator));
        });
    return set ? actor : ObjectHandle{};
}

// 지형 충돌 질의 높이다(값이 없으면 NaN 대신 시험 실패 — 단단한 칸만 묻는다).
double WalkSurfaceAt(World& world, ObjectHandle terrain, const Vec3d& location) noexcept {
    auto read = world.With<TerrainProxy>(
        terrain, [&](TerrainProxy& proxy) noexcept { return proxy.GetHeightAtLocation(location); });
    CHECK(read);
    CHECK(read && read.Value().HasValue());
    return read && read.Value().HasValue() ? *read.Value() : 0.0;
}

// 캐릭터가 지형 위에 서서 +X로 걷고(바닥 높이 = 지형 질의 높이 + 선 높이), 구멍 칸 위에서 떨어져
// 지형 아래로 내려간다. 지형 말고 다른 바닥은 없다.
TEST(Terrain_CharacterWalksAndFallsThroughHole) {
    Fixture fixture(true);
    fixture.subsystems[1] = TerrainWorldSubsystem::Type();
    fixture.game.worldSubsystems = Span<const WorldSubsystemType>(fixture.subsystems, 2);
    REQUIRE(fixture.Start());
    World& world = fixture.Current();
    REQUIRE(world.GetSubsystem<TerrainWorldSubsystem>() != nullptr);
    const ObjectHandle terrain = WalkSpawnTerrain(world, fixture.allocator);
    REQUIRE(!terrain.IsNull());

    ObjectHandle character;
    ObjectHandle movement;
    REQUIRE(fixture.SpawnCharacter(
        Vec3d(WalkStartX, 0.0, WalkSurfaceZ + StandHeight + WalkSpawnClearance), character,
        movement));
    fixture.Frames(WalkSettleFrames);
    CHECK(ModeOf(world, movement) == MovementMode::Walking);
    const Vec3d standing = LocationOf(world, character);
    CHECK(Near(WalkSurfaceAt(world, terrain, standing), WalkSurfaceZ));
    CHECK(Near(standing.z, WalkSurfaceZ + StandHeight, HeightTolerance));

    // 구멍 쪽(+X)으로 걷는다. 단단한 칸 위에서는 지형 높이에 서 있고, 구멍 위에서 떨어진다.
    bool fell = false;
    for (int32 frame = 0; frame < WalkMaxWalkFrames && !fell; ++frame) {
        Push(world, character, Vec3d(1.0, 0.0, 0.0));
        fixture.Frames(1);
        const Vec3d location = LocationOf(world, character);
        if (ModeOf(world, movement) == MovementMode::Falling) {
            fell = true;
            CHECK(location.x > WalkSolidLimitX);
            continue;
        }

        if (location.x < WalkSolidLimitX) {
            CHECK(Near(location.z, WalkSurfaceAt(world, terrain, location) + StandHeight,
                       HeightTolerance));
        }
    }

    REQUIRE(fell);
    fixture.Frames(WalkFallFrames);
    const Vec3d fallen = LocationOf(world, character);
    CHECK(ModeOf(world, movement) == MovementMode::Falling);
    CHECK(fallen.z < WalkSurfaceZ - WalkFallDepth);
}

} // namespace terrain_character_walk_tests_file
