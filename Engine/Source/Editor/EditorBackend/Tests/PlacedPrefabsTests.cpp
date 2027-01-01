#include "PlacedPrefabEditTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/PlacedPrefabs.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <TestSupport/Test.h>

// 레벨에 prefab을 놓고, 찾고, 지우는 편집의
// 시험이다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절 PF10b4): 놓기의 undo·redo, 실패하면
// 아무것도 놓지 않기, 거부의 까닭, 인자, 기록하지 않는 길. 지운 것을 되살리는 경우는
// PlacedPrefabsRestoreTests.cpp다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace placed_prefabs_tests_file {

using namespace rocks::placed_prefab_edit_test;
using editor::CheckPrefabPlace;
using editor::DestroyActorsRecorded;
using editor::FindPlacedPrefab;
using editor::ListPlacedPrefabs;
using editor::PlacedPrefabFailure;
using editor::PlacedPrefabRefusal;
using editor::PlacePrefabsRecorded;
using editor::RemovePlacedPrefabsRecorded;
using editor::TransactionScope;

TEST(PlacedPrefabEdit_PlaceUndoRedoKeepsHandles) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    const PrefabPlace places[] = {PlaceAt(GroupPrefabId, 300.0), PlaceAt(GroupPrefabId, 500.0)};
    Guid keys[2];
    {
        TransactionScope scope(history, "Place");
        REQUIRE(PlacePrefabsRecorded(history, world, scene.Level(), places, keys));
    }

    CHECK(history.UndoCount() == 1);
    CHECK(!(keys[0] == Guid{}) && !(keys[1] == Guid{}) && !(keys[0] == keys[1]));
    CHECK(scene.PlacedCount() == 3);
    const Array<ObjectHandle> first = scene.ActorsOf(keys[0]);
    const Array<ObjectHandle> second = scene.ActorsOf(keys[1]);
    REQUIRE(first.Size() == 1 && second.Size() == 1);
    const PlacedPrefab found = FindPlacedPrefab(world, second[0]);
    CHECK(found.key == keys[1] && found.prefab == FixedId(GroupPrefabId) && found.expanded);
    CHECK(found.transform.translation == Vec3d(500.0, 0.0, 0.0));
    const Guid entity = world.GetEntityId(first[0]);

    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(scene.PlacedCount() == 1);
        CHECK(!scene.IsAlive(first[0]) && !scene.IsAlive(second[0]));
        CHECK(FindPlacedPrefab(world, first[0]).key == Guid{});
        auto redone = history.Redo();
        REQUIRE(redone);
        // 여러 개를 놓아도 단계는 하나다.
        CHECK(redone.Value().structuralApplied == 1);
        CHECK(scene.PlacedCount() == 3);
        CHECK(FindPlacedPrefab(world, first[0]).key == keys[0]);
        CHECK(FindPlacedPrefab(world, second[0]).key == keys[1]);
        CHECK(world.GetEntityId(first[0]) == entity);
        CHECK(world.Objects().Stats().heldSlots == 0);
    }
}

// 마지막 것이 실패하면 앞서 놓은 것도 없고 기록도 남지 않는다.
TEST(PlacedPrefabEdit_FailedPlaceLeavesNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    const Guid untouched{1, 2};
    Guid keys[2] = {untouched, untouched};
    PlacedPrefabFailure failure;
    {
        TransactionScope scope(history, "Place");
        const PrefabPlace missing[] = {PlaceAt(GroupPrefabId, 0.0), PlaceAt(UnknownAssetId, 0.0)};
        CHECK(ErrorOf(PlacePrefabsRecorded(history, world, scene.Level(), missing, keys,
                                           &failure)) == ErrorCode::NotFound);
        CHECK(failure.index == 1 && failure.refusal == PlacedPrefabRefusal::MissingPrefab);
        const PrefabPlace level[] = {PlaceAt(GroupPrefabId, 0.0), PlaceAt(GroupLevelId, 0.0)};
        CHECK(ErrorOf(PlacePrefabsRecorded(history, world, scene.Level(), level, keys, &failure)) ==
              ErrorCode::TypeMismatch);
        CHECK(failure.index == 1 && failure.refusal == PlacedPrefabRefusal::NotPrefab);
    }

    CHECK(keys[0] == untouched && keys[1] == untouched);
    CHECK(scene.PlacedCount() == 1);
    CHECK(history.UndoCount() == 0);
}

TEST(PlacedPrefabEdit_CheckUsesTheAssetIndex) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    CHECK(CheckPrefabPlace(world, scene.Level(), FixedId(GroupPrefabId)) ==
          PlacedPrefabRefusal::None);
    CHECK(CheckPrefabPlace(world, scene.Level(), FixedId(GroupLevelId)) ==
          PlacedPrefabRefusal::NotPrefab);
    CHECK(CheckPrefabPlace(world, scene.Level(), FixedId(UnknownAssetId)) ==
          PlacedPrefabRefusal::MissingPrefab);
    CHECK(CheckPrefabPlace(world, scene.Level(), AssetId{}) == PlacedPrefabRefusal::MissingPrefab);
}

TEST(PlacedPrefabEdit_RefusesBadArguments) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.Start());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    Guid keys[2];
    const PrefabPlace one[] = {PlaceAt(GroupPrefabId, 0.0)};
    CHECK(ErrorOf(PlacePrefabsRecorded(history, world, scene.Level(), {}, {})) ==
          ErrorCode::InvalidArgument);
    CHECK(ErrorOf(PlacePrefabsRecorded(history, world, scene.Level(), one, keys)) ==
          ErrorCode::InvalidArgument);
    PrefabPlace tilted[] = {PlaceAt(GroupPrefabId, 0.0)};
    tilted[0].transform.rotation.w = 2.0;
    CHECK(ErrorOf(PlacePrefabsRecorded(history, world, scene.Level(), tilted,
                                       Span<Guid>(keys, 1))) == ErrorCode::InvalidArgument);

    const Guid existing = FindPlacedPrefab(world, scene.expanded.Expanded()).key;
    REQUIRE(!(existing == Guid{}));
    const Guid twice[] = {existing, existing};
    const Guid unknown[] = {existing, Guid{7, 7}};
    const Guid empty[] = {Guid{}};
    CHECK(ErrorOf(RemovePlacedPrefabsRecorded(history, world, {})) == ErrorCode::InvalidArgument);
    CHECK(ErrorOf(RemovePlacedPrefabsRecorded(history, world, twice)) ==
          ErrorCode::InvalidArgument);
    CHECK(ErrorOf(RemovePlacedPrefabsRecorded(history, world, empty)) ==
          ErrorCode::InvalidArgument);
    CHECK(ErrorOf(RemovePlacedPrefabsRecorded(history, world, unknown)) == ErrorCode::NotFound);
    CHECK(scene.PlacedCount() == 1 && history.UndoCount() == 0);
}

// 열린 Transaction이 없으면 기록하지 않는다. Actor 하나로 지워도 인스턴스 전체가 없어진다.
TEST(PlacedPrefabEdit_WithoutTransaction) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.Start() && scene.AuthorPair());
    World& world = scene.GetWorld();
    TransactionHistory& history = scene.History();
    const PrefabPlace places[] = {PlaceAt(PairPrefabId, 0.0), PlaceAt(GroupPrefabId, 0.0)};
    Guid keys[2];
    REQUIRE(PlacePrefabsRecorded(history, world, scene.Level(), places, keys));
    CHECK(history.UndoCount() == 0 && scene.PlacedCount() == 3);
    const Array<ObjectHandle> pair = scene.ActorsOf(keys[0]);
    REQUIRE(pair.Size() == 2);

    const ObjectHandle one[] = {pair[1]};
    REQUIRE(DestroyActorsRecorded(history, world, one));
    REQUIRE(world.Settle());
    CHECK(scene.ActorsOf(keys[0]).IsEmpty() && scene.PlacedCount() == 2);
    REQUIRE(RemovePlacedPrefabsRecorded(history, world, Span<const Guid>(&keys[1], 1)));
    CHECK(scene.PlacedCount() == 1 && history.UndoCount() == 0);
}

} // namespace placed_prefabs_tests_file

#endif
