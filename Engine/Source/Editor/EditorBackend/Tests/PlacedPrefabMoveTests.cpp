#include "PlacedPrefabEditTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/PlacedPrefabMove.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabSubsystem.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.h>

// 놓은 prefab 인스턴스를 통째로 옮기는 시험이다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절
// "옮기기(E4)").
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace placed_prefab_move_tests_file {

using namespace rocks::placed_prefab_edit_test;
using editor::FindPlacedPrefab;
using editor::MovePlacedPrefabsRecorded;
using editor::PlacedPrefabMove;
using editor::PlacePrefabsRecorded;
using editor::RemovePlacedPrefabsRecorded;
using editor::TransactionScope;

namespace {

Transform At(double x, double y) noexcept {
    Transform at;
    at.translation = Vec3d(x, y, 0.0);
    return at;
}

struct MoveScene : EditScene {
    using EditScene::EditScene;

    bool Place(Guid (&keys)[2]) noexcept {
        TransactionScope scope(History(), "Place");
        const PrefabPlace places[] = {PlaceAt(GroupPrefabId, 100.0), PlaceAt(GroupPrefabId, 200.0)};
        return PlacePrefabsRecorded(History(), GetWorld(), Level(), places, keys).IsOk();
    }

    Vec3d PlaceOf(const Guid& key) noexcept {
        const Array<ObjectHandle> actors = ActorsOf(key);
        return actors.IsEmpty() ? Vec3d(-1.0, -1.0, -1.0)
                                : FindPlacedPrefab(GetWorld(), actors[0]).transform.translation;
    }

    usize OverrideCount(const Guid& key) noexcept {
        PrefabWorld& prefabs = *GetWorld().GetSubsystem<PrefabSubsystem>()->Prefabs();
        const PrefabInstanceRecord* record = prefabs.FindInstance(prefabs.FindInstanceByGuid(key));
        return record != nullptr ? record->overrides.values.Size() : 1;
    }
};

} // namespace

// 여러 개를 옮겨도 undo 한 번이다. 그대로인 것만 있으면 기록이 없다.
TEST(PlacedPrefabMove_RecordsOnce) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MoveScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    Guid keys[2];
    REQUIRE(scene.Place(keys));
    const usize recorded = history.UndoCount();
    const Transform to[] = {At(150.0, 10.0), At(250.0, 20.0)};
    {
        TransactionScope scope(history, "Move");
        REQUIRE(MovePlacedPrefabsRecorded(history, world, keys, to));
    }

    CHECK(history.UndoCount() == recorded + 1);
    CHECK(scene.PlaceOf(keys[0]) == to[0].translation);
    CHECK(scene.PlaceOf(keys[1]) == to[1].translation);
    CHECK(scene.OverrideCount(keys[0]) == 0);
    REQUIRE(history.Undo());
    CHECK(scene.PlaceOf(keys[0]) == Vec3d(100.0, 0.0, 0.0));
    CHECK(scene.PlaceOf(keys[1]) == Vec3d(200.0, 0.0, 0.0));
    REQUIRE(history.Redo());
    CHECK(scene.PlaceOf(keys[0]) == to[0].translation);

    {
        TransactionScope scope(history, "Same");
        REQUIRE(MovePlacedPrefabsRecorded(history, world, keys, to));
    }

    CHECK(history.UndoCount() == recorded + 1);

    // 하나라도 없는 열쇠면 아무것도 옮기지 않는다.
    const Guid wrong[] = {keys[0], FixedId(UnknownAssetId).value};
    const Transform back[] = {At(0.0, 0.0), At(0.0, 0.0)};
    {
        TransactionScope scope(history, "Wrong");
        CHECK(MovePlacedPrefabsRecorded(history, world, wrong, back).Error() ==
              ErrorCode::NotFound);
        CHECK(MovePlacedPrefabsRecorded(history, world, keys, Span<const Transform>(back, 1))
                  .Error() == ErrorCode::InvalidArgument);
    }

    CHECK(scene.PlaceOf(keys[0]) == to[0].translation);
}

// 옮긴 뒤 지우고 차례로 undo하면 되살아난 인스턴스를 열쇠로 찾아 되돌린다.
TEST(PlacedPrefabMove_FollowsRestoredInstance) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MoveScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    Guid keys[2];
    REQUIRE(scene.Place(keys));
    const Span<const Guid> first(keys, 1);
    const Transform to[] = {At(150.0, 10.0)};
    {
        TransactionScope scope(history, "Move");
        REQUIRE(MovePlacedPrefabsRecorded(history, world, first, to));
    }

    {
        TransactionScope scope(history, "Delete");
        REQUIRE(RemovePlacedPrefabsRecorded(history, world, first));
    }

    REQUIRE(history.Undo());
    CHECK(scene.PlaceOf(keys[0]) == to[0].translation);
    REQUIRE(history.Undo());
    CHECK(scene.PlaceOf(keys[0]) == Vec3d(100.0, 0.0, 0.0));
}

// 끄는 동안은 기록하지 않고 끝낼 때 하나만 남긴다. 취소와 부수기는 처음 자리로 되돌린다.
TEST(PlacedPrefabMove_DragRecordsAtCommit) {
    AssetEnv env;
    REQUIRE(env.Ready());
    MoveScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    Guid keys[2];
    REQUIRE(scene.Place(keys));
    const usize recorded = history.UndoCount();
    PlacedPrefabMove move;
    CHECK(move.Begin(history, world, keys).Error() == ErrorCode::NotFound);
    CHECK(move.Update({}).Error() == ErrorCode::NotReady);
    const Transform middle[] = {At(110.0, 0.0), At(210.0, 0.0)};
    const Transform last[] = {At(120.0, 0.0), At(200.0, 0.0)};
    {
        TransactionScope scope(history, "Drag");
        REQUIRE(move.Begin(history, world, keys));
        CHECK(move.Begin(history, world, keys).Error() == ErrorCode::Busy);
        REQUIRE(move.Update(middle));
        CHECK(scene.PlaceOf(keys[1]) == middle[1].translation);
        CHECK(!history.Undo());
        REQUIRE(move.Update(last));
        REQUIRE(move.Commit());
        CHECK(!move.IsActive());
    }

    CHECK(history.UndoCount() == recorded + 1);
    REQUIRE(history.Undo());
    CHECK(scene.PlaceOf(keys[0]) == Vec3d(100.0, 0.0, 0.0));
    REQUIRE(history.Redo());
    CHECK(scene.PlaceOf(keys[0]) == last[0].translation);

    {
        TransactionScope scope(history, "Cancel");
        PlacedPrefabMove dropped;
        REQUIRE(dropped.Begin(history, world, keys));
        REQUIRE(dropped.Update(middle));
    }

    CHECK(scene.PlaceOf(keys[0]) == last[0].translation);
    CHECK(history.UndoCount() == recorded + 1);
}

} // namespace placed_prefab_move_tests_file

#endif
