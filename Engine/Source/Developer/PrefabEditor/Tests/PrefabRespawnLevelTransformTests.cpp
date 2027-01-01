#include <Base/InitializerList.h>
#include <PrefabEditor/PrefabNestedEdit.h>
#include <PrefabEditor/PrefabRebase.h>
#include <math.h>
#include <stdio.h>
#include "PrefabLayeredTestScene.h"

// 옮긴 Level(Level Transform)의 배치 인스턴스를 편집기가 다시 펼칠 때의 자리 시험이다(Docs/Design/
// Prefab/38-Pf10Stages.ko.md 16.45.13절 PF10-0). 배치 기록은 레벨 좌표이고 펼친 인스턴스는
// World 좌표다. 원형을 다시 저장한 전파, 그 undo, 실패한 전파의 되돌림, 추가 중첩 더하기와 빼기가
// 모두 인스턴스를 제자리에 둬야 하고, 저장한 레벨을 다시 열어도 배치 기록이 처음 값이어야 한다.
// 레벨이 준 Actor라는 표시(World::IsActorFromLevel)도 이어진다.
//
// 배치는 원점이 아니고 회전과 scale이 있다. Level은 이동만, 이동과 회전, 이동·회전·scale 셋이다.
// 이동만 있으면 회전을 빠뜨린 계산이, 회전이 없으면 곱하는 순서가 틀린 계산이 드러나지 않는다.
namespace rocks::prefab_placement_test::respawn_level_transform_file {

using namespace layered_test;

namespace {

constexpr double PlaceTolerance = 1.0e-9;
// sin(45도) = cos(45도)다(yaw 90도 quaternion 성분).
constexpr double HalfRightAngle = 0.70710678118654752440;
constexpr Guid MovedInstance{0x52455350ull, 1};
// 레벨을 만드는 World, 옮겨 여는 World, 저장한 뒤 다시 여는 World의 이름 salt다.
constexpr uint64 AuthorLevelSalt = 71;
constexpr uint64 MovedSalt = 72;
constexpr uint64 ReopenedSalt = 73;

Quatd YawRightAngle() noexcept {
    return Quatd(0.0, 0.0, HalfRightAngle, HalfRightAngle);
}

// 배치의 레벨 좌표다: 위치 (100, 200, 30), yaw 90도, scale 2.
Transform PlacedAt() noexcept {
    Transform at = At(100.0, 200.0, 30.0);
    at.rotation = YawRightAngle();
    at.scale = Vec3d(2.0, 2.0, 2.0);
    return at;
}

// 추가 중첩 G의 원점이다(인스턴스 root 공간). 배치의 yaw와 scale을 거치면 레벨 좌표로 (0, 20, 0)
// 만큼 떨어진다.
Transform LayerOrigin() noexcept {
    return At(10.0, 0.0, 0.0);
}

// Level Transform 하나와, 그 Level에 펼친 배치와 추가 중첩의 World 자리다(손으로 계산한 값).
struct MovedCase {
    const char* name = nullptr;
    Transform level;
    Transform placed;
    Vec3d layer;
};

Transform MakeTransform(const Vec3d& translation, const Quatd& rotation, double scale) noexcept {
    Transform out;
    out.translation = translation;
    out.rotation = rotation;
    out.scale = Vec3d(scale, scale, scale);
    return out;
}

// 이동만: (100, 200, 30) + (1000, 50, 0).
MovedCase Translated() noexcept {
    const Vec3d origin(1000.0, 50.0, 0.0);
    return {"translated", MakeTransform(origin, Quatd::Identity(), 1.0),
            MakeTransform(Vec3d(1100.0, 250.0, 30.0), YawRightAngle(), 2.0),
            Vec3d(1100.0, 270.0, 30.0)};
}

// yaw 90도는 (x, y)를 (-y, x)로 옮긴다: (-200, 100, 30) + (1000, 50, 0), 회전은 yaw 180도다.
MovedCase Rotated() noexcept {
    const Vec3d origin(1000.0, 50.0, 0.0);
    return {"rotated", MakeTransform(origin, YawRightAngle(), 1.0),
            MakeTransform(Vec3d(800.0, 150.0, 30.0), Quatd(0.0, 0.0, 1.0, 0.0), 2.0),
            Vec3d(780.0, 150.0, 30.0)};
}

// 회전하고 두 배로 키운다: (-400, 200, 60) + (1000, 50, 0), scale은 4다.
MovedCase Scaled() noexcept {
    const Vec3d origin(1000.0, 50.0, 0.0);
    return {"scaled", MakeTransform(origin, YawRightAngle(), 2.0),
            MakeTransform(Vec3d(600.0, 250.0, 60.0), Quatd(0.0, 0.0, 1.0, 0.0), 4.0),
            Vec3d(560.0, 250.0, 60.0)};
}

bool NearVector(const char* what, const Vec3d& value, const Vec3d& expected) noexcept {
    const bool same = fabs(value.x - expected.x) <= PlaceTolerance &&
                      fabs(value.y - expected.y) <= PlaceTolerance &&
                      fabs(value.z - expected.z) <= PlaceTolerance;
    if (!same) {
        printf("  %s (%.12g, %.12g, %.12g), expected (%.12g, %.12g, %.12g)\n", what, value.x,
               value.y, value.z, expected.x, expected.y, expected.z);
    }

    return same;
}

bool NearTransform(const char* what, const Transform& value, const Transform& expected) noexcept {
    // q와 -q는 같은 회전이다. yaw 180도는 부호가 갈리는 자리라 둘 다 받는다.
    const Quatd& want = expected.rotation;
    const bool rotated =
        value.rotation.Equals(want, PlaceTolerance) ||
        value.rotation.Equals(Quatd(-want.x, -want.y, -want.z, -want.w), PlaceTolerance);
    if (!rotated) {
        printf("  %s rotation (%.12g, %.12g, %.12g, %.12g)\n", what, value.rotation.x,
               value.rotation.y, value.rotation.z, value.rotation.w);
    }

    const bool moved = NearVector(what, value.translation, expected.translation);
    return NearVector("scale", value.scale, expected.scale) && moved && rotated;
}

// 배치 하나(Lamp, FirstInstance)가 든 LevelId를 저장하고, 편집 World에 level만큼 옮겨 연 장면이다.
struct MovedScene {
    explicit MovedScene(const char* name) noexcept : scene(name), side(scene) {
        // 층 원형은 패키지 집합과 같은 이름 pool을 요구한다.
        scene.worldNames = &scene.env.names;
    }

    bool Open(const Transform& level) noexcept {
        if (!scene.ready) {
            return false;
        }

        {
            EditorSide author(scene);
            if (!author.Start(AuthorLevelSalt) || !author.Open() ||
                !author.Place(FirstInstance, PlacedAt()) || !author.Save()) {
                return false;
            }
        }

        if (!side.Start(MovedSalt)) {
            return false;
        }

        auto opened = OpenLevelInstance(scene.env.allocator, *scene.set, *side.world,
                                        FixedId(LevelId), {level, MovedInstance}, nullptr);
        if (!opened || opened.Value().failedPlacements != 0) {
            return false;
        }

        side.level = opened.Value().level;
        instance =
            side.prefabs->FindInstanceByGuid(PrefabInstanceKey(MovedInstance, FirstInstance));
        return instance.IsValid();
    }

    // id가 expected(World 좌표)에 있고, 되쓸 배치 기록은 처음 레벨 좌표이며, 레벨이 준 Actor다.
    bool InPlace(const char* step, PrefabInstanceId id, const Transform& expected) noexcept {
        const PrefabInstanceRecord* record = side.prefabs->FindInstance(id);
        if (record == nullptr || record->actors.IsEmpty()) {
            printf("  %s: the instance is gone\n", step);
            return false;
        }

        const ObjectHandle actor = record->actors[0];
        bool same = NearTransform(step, record->transform, expected);
        auto root = side.world->With<SceneComponent>(
            RootOf(*side.world, actor),
            [](SceneComponent& value) noexcept { return value.TryWorldTransform(); });
        same = root && NearTransform(step, root.Value(), expected) && same;
        PrefabPlacement captured(scene.env.allocator);
        same = CapturePrefabPlacement(*side.prefabs, id, {}, captured).IsOk() &&
               NearTransform(step, captured.transform, PlacedAt()) && same;
        if (!side.world->IsActorFromLevel(actor)) {
            printf("  %s: the actor is no longer marked as placed by the level\n", step);
            return false;
        }

        return same;
    }

    // 지금 레벨을 저장하고 다른 World에 옮기지 않고 연다: 배치가 처음 레벨 좌표에 있는가.
    bool ReopensInPlace() noexcept {
        if (!side.Save()) {
            printf("  the moved level could not be saved\n");
            return false;
        }

        EditorSide reopened(scene);
        if (!reopened.Start(ReopenedSalt) || !reopened.Open()) {
            printf("  the saved level could not be opened\n");
            return false;
        }

        const PrefabInstanceId id = reopened.prefabs->FindInstanceByGuid(FirstInstance);
        const PrefabInstanceRecord* record = reopened.prefabs->FindInstance(id);
        return record != nullptr && NearTransform("reopened", record->transform, PlacedAt());
    }

    // 원형을 바꿔 다시 저장한다(전파 대상이 된다).
    bool ReviseArchetype() noexcept {
        return SetPartSetting(*scene.author, scene.authored, RevisedSetting) &&
               scene.SaveAuthored();
    }

    PlacementScene scene;
    EditorSide side;
    PrefabInstanceId instance;
};

// 제자리 갱신을 건너뛰고 늘 다시 펼치는 선택이다. before는 undo 입력이다.
PrefabRebaseOptions RespawnOptions() noexcept {
    PrefabRebaseOptions options;
    options.respawnOnly = true;
    options.before = true;
    return options;
}

void CheckRebase(const MovedCase& moved) noexcept {
    MovedScene scene(moved.name);
    REQUIRE(scene.Open(moved.level));
    CHECK(scene.InPlace("opened", scene.instance, moved.placed));
    REQUIRE(scene.ReviseArchetype());

    PrefabRebaseResult result(scene.scene.env.allocator);
    REQUIRE(RebasePrefabInstance(*scene.side.sync, {}, scene.instance, RespawnOptions(), result));
    REQUIRE(result.rebased && !result.inPlace);
    CHECK(PartSetting(*scene.side.world, scene.side.ActorOf(result.current)) == RevisedSetting);
    CHECK(scene.InPlace("rebased", result.current, moved.placed));

    PrefabRebaseResult undo(scene.scene.env.allocator);
    REQUIRE(RespawnPrefabPlacementInstance(*scene.side.sync, {}, result.current, result.before, {},
                                           undo));
    REQUIRE(undo.rebased);
    CHECK(scene.InPlace("undone", undo.current, moved.placed));
    CHECK(scene.ReopensInPlace());
}

void CheckRestore(const MovedCase& moved) noexcept {
    MovedScene scene(moved.name);
    REQUIRE(scene.Open(moved.level));
    World& author = *scene.scene.author;
    auto authorLevel = author.GetActorLevel(scene.scene.authored);
    REQUIRE(authorLevel);
    auto extra =
        author.SpawnActor<SubobjectActor>(SpawnParams::At(Transform{}, authorLevel.Value()));
    REQUIRE(extra);

    // 새 노드가 쓸 Entity ID를 레벨의 Actor가 먼저 쓴다. 그래서 다음 원형을 펼치지 못한다.
    // SpawnActor는 준 값을 그대로 World의 ID로 쓰므로 레벨 인스턴스의 유도까지 한 값을 준다.
    SpawnParams blocking;
    blocking.level = scene.side.level;
    blocking.entityGuid = PrefabInstanceKey(
        MovedInstance, DerivePrefabEntityId(FirstInstance, EntityOf(author, extra.Value())));
    auto blocker = scene.side.world->SpawnActor<SaveActor>(blocking);
    REQUIRE(blocker);
    const ObjectHandle roots[] = {scene.scene.authored, extra.Value()};
    REQUIRE(SavePrefab(scene.scene.env.allocator, *scene.scene.set, scene.scene.lock, author,
                       MakePrefabBodySaveInput(roots), FixedId(PrefabId)));

    PrefabRebaseResult result(scene.scene.env.allocator);
    auto rebased =
        RebasePrefabInstance(*scene.side.sync, {}, scene.instance, RespawnOptions(), result);
    REQUIRE(!rebased);
    CHECK(rebased.Error() == ErrorCode::AlreadyExists);
    REQUIRE(result.current.IsValid());
    CHECK(result.current != scene.instance);
    CHECK(scene.InPlace("restored", result.current, moved.placed));

    // 막던 Actor를 치워야 다시 열 때 새 원형이 펼쳐진다.
    REQUIRE(scene.side.world->DestroyActor(blocker.Value()));
    CHECK(scene.ReopensInPlace());
}

void CheckNestedEdit(const MovedCase& moved) noexcept {
    MovedScene scene(moved.name);
    REQUIRE(scene.Open(moved.level));
    World& world = *scene.side.world;
    const Guid node = EntityOf(*scene.scene.author, scene.scene.authored);

    PrefabLevelInstanceEditInput input;
    input.sync = scene.side.sync.Get();
    input.instance = scene.instance;
    auto added = AddLevelInstanceAddedNested(input, LayerNode, FixedId(PrefabId), LayerOrigin());
    REQUIRE(added);
    CHECK(scene.InPlace("added", added.Value(), moved.placed));
    auto layer = LayerNodeOf(*scene.side.prefabs, added.Value(), node);
    REQUIRE(layer);
    auto location = world.With<SceneComponent>(
        RootOf(world, layer.Value()),
        [](SceneComponent& value) noexcept { return value.WorldLocation(); });
    REQUIRE(location);
    CHECK(NearVector("layer", location.Value(), moved.layer));

    input.instance = added.Value();
    auto removed = RemoveLevelInstanceAddedNested(input, LayerNode);
    REQUIRE(removed);
    CHECK(scene.InPlace("removed", removed.Value(), moved.placed));
    CHECK(scene.ReopensInPlace());
}

} // namespace

// 원형을 다시 저장한 뒤의 전파와 그 undo가 인스턴스를 제자리에 둔다.
TEST(PrefabRespawn_LevelTransformRebase) {
    for (const MovedCase& moved : {Translated(), Rotated(), Scaled()}) {
        CheckRebase(moved);
    }
}

// 다음 원형을 펼치지 못해 바꾸기 전 상태로 되돌려도 제자리다.
TEST(PrefabRespawn_LevelTransformRestore) {
    for (const MovedCase& moved : {Translated(), Rotated(), Scaled()}) {
        CheckRestore(moved);
    }
}

// 추가 중첩을 더하고 뺀 뒤에도 제자리이고, 더한 중첩도 제 원점에 펼쳐진다.
TEST(PrefabRespawn_LevelTransformNestedEdit) {
    for (const MovedCase& moved : {Translated(), Rotated(), Scaled()}) {
        CheckNestedEdit(moved);
    }
}

} // namespace rocks::prefab_placement_test::respawn_level_transform_file
