#include "PrefabPlacementTestScene.h"

#include <ObjectSerialization/ObjectGraph.h>
#include <Prefab/PrefabSpawn.h>
#include <World/WorldCreationPermit.h>
#include <math.h>
#include <stdio.h>

// 옮긴 Level의 배치 시험이다(Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42.2절 T4): 배치
// 기록은 레벨 좌표이고 펼친 인스턴스는 레벨 Transform을 곱한 World 좌표에 놓인다(직접 배치·편입
// 펼치기 같은 함수). 인스턴스 기록은 World 값이고, 배치 기록으로 되쓰는 Capture는 레벨 좌표로
// 되돌린다. 복사의 transform 인자는 World 좌표다.

namespace rocks::prefab_placement_level_transform_tests_file {

using namespace prefab_placement_test;

namespace {

constexpr double PlacementTolerance = 1.0e-9;
// sin(45도) = cos(45도)다(yaw 90도 quaternion 성분).
constexpr double HalfRightAngle = 0.70710678118654752440;
constexpr Guid MovedLevelInstance{0x4d4f5645ull, 1};
constexpr double MovedX = 1000.0;
constexpr double CopyX = 500.0;

Quatd YawRightAngle() noexcept {
    return Quatd(0.0, 0.0, HalfRightAngle, HalfRightAngle);
}

bool NearVector(const Vec3d& value, double x, double y, double z) noexcept {
    const bool same = fabs(value.x - x) <= PlacementTolerance &&
                      fabs(value.y - y) <= PlacementTolerance &&
                      fabs(value.z - z) <= PlacementTolerance;
    if (!same) {
        printf("  vector (%.12g, %.12g, %.12g), expected (%g, %g, %g)\n", value.x, value.y, value.z,
               x, y, z);
    }

    return same;
}

bool NearRotation(const Quatd& value, const Quatd& expected) noexcept {
    const bool same = value.Equals(expected, PlacementTolerance);
    if (!same) {
        printf("  rotation (%.12g, %.12g, %.12g, %.12g)\n", value.x, value.y, value.z, value.w);
    }

    return same;
}

// side World에 빈 Level을 저장했다가 levelTransform으로 다시 편입한다(레벨 인스턴스 — 실패하면
// null).
ObjectHandle AdoptMovedLevel(EditorSide& side, const Transform& levelTransform) noexcept {
    World& world = *side.world;
    Allocator& allocator = side.scene.env.allocator;
    auto source = world.CreateLevel("MovedSource");
    if (!source) {
        return ObjectHandle{};
    }

    auto bytes = SaveObjectGraph(allocator, world.Objects(), world.Access(), source.Value());
    if (!bytes) {
        return ObjectHandle{};
    }

    auto permit = world.BeginExternalCreation();
    if (!permit) {
        return ObjectHandle{};
    }

    ObjectGraphLoadOptions loadOptions;
    loadOptions.worldOnlyCreationKey = permit.Value().CreationKey();
    auto loaded = LoadObjectGraph(allocator, world.Objects(), side.scene.env.types, world.Access(),
                                  bytes.Value().View(), loadOptions);
    if (!loaded) {
        permit.Value().Release();
        return ObjectHandle{};
    }

    const ObjectHandle level = loaded.Value().Handle();
    LevelAdoptOptions options;
    options.levelInstanceGuid = MovedLevelInstance;
    options.levelTransform = levelTransform;
    auto adopted = world.AdoptLevel(Move(loaded.Value()), Move(options));
    permit.Value().Release();
    return adopted ? level : ObjectHandle{};
}

// 인스턴스 첫 Actor root의 World 위치다.
Vec3d RootLocation(EditorSide& side, PrefabInstanceId id) noexcept {
    Vec3d out;
    const ObjectHandle actor = side.ActorOf(id);
    ObjectHandle root;
    (void)side.world->With<Actor>(actor,
                                  [&](Actor& value) noexcept { root = value.RootComponent(); });
    (void)side.world->With<SceneComponent>(
        root, [&](SceneComponent& value) noexcept { out = value.WorldLocation(); });
    return out;
}

} // namespace

// 이동 (1000, 0, 0)·yaw 90도 Level: 배치 (100, 0, 0)은 (1000, 100, 0)에 펼쳐지고 인스턴스 기록은
// 그 World 값이다. Capture는 레벨 좌표 (100, 0, 0)·항등 회전으로 되돌린다. 편입 펼치기
// (SpawnLevelPlacements → OnSpawn)도 같다 — (0, 200, 0)은 (800, 0, 0)이다. 복사의 World
// transform (500, 0, 0)은 레벨 좌표 (0, 500, 0)·yaw -90도로 기록되어 다시 (500, 0, 0)에 펼쳐진다.
TEST(LevelTransform_PlacementsSpawnInWorldCoordinates) {
    PlacementScene scene("prefab-placement-level-transform");
    REQUIRE(scene.ready);
    EditorSide side(scene);
    REQUIRE(side.Start(61));
    Transform moved;
    moved.translation = Vec3d(MovedX, 0.0, 0.0);
    moved.rotation = YawRightAngle();
    side.level = AdoptMovedLevel(side, moved);
    REQUIRE(!side.level.IsNull());

    // 직접 배치(SpawnPrefabPlacement — 다시 펼치기와 같은 함수).
    auto placed = side.Place(FirstInstance, At(FirstX, 0.0, 0.0));
    REQUIRE(placed);
    const PrefabInstanceRecord* record = side.prefabs->FindInstance(placed.Value());
    REQUIRE(record != nullptr);
    CHECK(NearVector(record->transform.translation, MovedX, FirstX, 0.0));
    CHECK(NearRotation(record->transform.rotation, YawRightAngle()));
    CHECK(NearVector(RootLocation(side, placed.Value()), MovedX, FirstX, 0.0));
    PrefabPlacement captured(scene.env.allocator);
    REQUIRE(CapturePrefabPlacement(*side.prefabs, placed.Value(), {}, captured));
    CHECK(NearVector(captured.transform.translation, FirstX, 0.0, 0.0));
    CHECK(NearRotation(captured.transform.rotation, Quatd::Identity()));

    // 편입 펼치기(배치 기록 → OnSpawn).
    Array<InstancedStruct<>> placements(scene.env.allocator);
    InstancedStruct<> element;
    REQUIRE(element.Emplace<PrefabPlacement>(scene.env.types, scene.env.allocator));
    REQUIRE(side.Placement(SecondInstance, PrefabId, At(0.0, SecondY, 0.0),
                           *element.Get<PrefabPlacement>()));
    REQUIRE(placements.TryPushBack(Move(element)));
    REQUIRE(side.world->SetLevelPlacements(side.level, Move(placements)));
    auto spawned = side.world->SpawnLevelPlacements(side.level);
    REQUIRE(spawned);
    CHECK(spawned.Value() == 0);
    // 레벨 인스턴스로 편입한 Level의 배치는 World 안 열쇠로 찾는다(14.7절).
    const PrefabInstanceId second =
        side.prefabs->FindInstanceByGuid(PrefabInstanceKey(MovedLevelInstance, SecondInstance));
    REQUIRE(second.IsValid());
    CHECK(NearVector(RootLocation(side, second), MovedX - SecondY, 0.0, 0.0));
    // 배치 기록은 레벨 좌표 그대로다.
    CHECK(side.world->With<Level>(side.level, [&](Level& value) noexcept {
        REQUIRE(value.Placements().Size() == 1);
        const PrefabPlacement* kept = value.Placements()[0].Get<PrefabPlacement>();
        REQUIRE(kept != nullptr);
        CHECK(kept->transform.translation == Vec3d(0.0, SecondY, 0.0));
    }));

    // 복사: transform 인자는 World 좌표다.
    auto copy =
        DuplicatePrefabPlacement(*side.sync, placed.Value(), ThirdInstance, At(CopyX, 0.0, 0.0));
    REQUIRE(copy);
    const PrefabInstanceRecord* copied = side.prefabs->FindInstance(copy.Value());
    REQUIRE(copied != nullptr);
    CHECK(NearVector(copied->transform.translation, CopyX, 0.0, 0.0));
    CHECK(NearRotation(copied->transform.rotation, Quatd::Identity()));
    PrefabPlacement copyCaptured(scene.env.allocator);
    REQUIRE(CapturePrefabPlacement(*side.prefabs, copy.Value(), {}, copyCaptured));
    CHECK(NearVector(copyCaptured.transform.translation, 0.0, CopyX, 0.0));
    CHECK(NearRotation(copyCaptured.transform.rotation,
                       Quatd(0.0, 0.0, -HalfRightAngle, HalfRightAngle)));
}

} // namespace rocks::prefab_placement_level_transform_tests_file
