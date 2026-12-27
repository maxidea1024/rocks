#include <Base/Compiler.h>

// 레벨 메시 묶기 메뉴의 동작 시험이다(Docs/Design/RocksStrata 56.6절): 항목이 있는 때, 경로와 저장
// 물음, 물음 뒤에 상태가 바뀐 때, 갱신과 다시 만들기, 열린 레벨.
#if ROCKS_WITH_EDITOR_DATA

#include "MeshBatchCommandsTestSupport.h"

#include <LevelMeshBatching/LevelMeshBatch.h>

using namespace rocks;

namespace mesh_batch_commands_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::MeshBatchOffReason;
using editor_level_session_test::MainLevelId;
using editor_level_session_test::OtherLevelId;
using mesh_batch_source_test::AddMeshesToLevel;
using mesh_batch_source_test::ChairMesh;
using mesh_batch_source_test::TableMesh;
using mesh_batch_test::BatchPath;
using mesh_batch_test::CommandScene;
using mesh_batch_test::SaveAnswer;
using mesh_batch_test::SecondBatchPath;

namespace {

// 만든 prefab의 원본이 Other 레벨인지다.
bool IsBatchOfOther(CommandScene& scene, StringView path) noexcept {
    const AssetId made = scene.IdOf(path);
    return !made.IsNull() && FindMeshBatchSource(scene.jobs.Session().Service().Index(), made) ==
                                 FixedId(OtherLevelId);
}

} // namespace

TEST(MeshBatchCommands_ShowOnlyForOneAssetOutsideTryout) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    const AssetId level[] = {FixedId(OtherLevelId)};
    const AssetId both[] = {FixedId(OtherLevelId), FixedId(MainLevelId)};
    CHECK(scene.commands.LevelToBatch(level) == level[0]);
    CHECK((scene.commands.LevelToBatch(both).IsNull() &&
           scene.commands.LevelToBatch(Span<const AssetId>()).IsNull()));
    CHECK(!scene.commands.HasBatchesOf(level[0]));
    // 묶음이 아닌 에셋에는 다시 만들기가 없다.
    CHECK(scene.commands.PrefabToRebuild(level).IsNull());

    scene.Create();
    const AssetId prefab[] = {scene.IdOf(BatchPath)};
    REQUIRE(!prefab[0].IsNull());
    CHECK(scene.commands.HasBatchesOf(level[0]));
    CHECK(!scene.commands.HasBatchesOf(FixedId(MainLevelId)));
    CHECK(scene.commands.PrefabToRebuild(prefab) == prefab[0]);

    scene.tryout.running = true;
    CHECK((scene.commands.LevelToBatch(level).IsNull() &&
           scene.commands.PrefabToRebuild(prefab).IsNull()));
    CHECK(!scene.commands.HasBatchesOf(level[0]));
    scene.tryout.running = false;
    scene.hasShell = false;
    CHECK((scene.commands.LevelToBatch(level).IsNull() &&
           scene.commands.PrefabToRebuild(prefab).IsNull()));
}

// 처음 값은 레벨의 폴더와 비어 있는 첫 이름이다. 고른 이름 그대로 만든다.
TEST(MeshBatchCommands_CreateAsksForAFreeNameBesideTheLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    // Cancel이면 아무것도 만들지 않는다.
    scene.Create(StringView());
    CHECK((scene.prompts.folder.View() == "/Game/Maps" &&
           scene.prompts.name.View() == "Other_Batch"));
    CHECK(scene.jobs.Session().History().PeekUndo() == nullptr);

    scene.Create();
    CHECK(IsBatchOfOther(scene, BatchPath));
    CHECK(scene.saving.asked == 0);
    scene.Create(StringView());
    CHECK(scene.prompts.name.View() == "Other_Batch1");

    // 이미 쓰는 이름을 고르면 다른 이름으로 만들지 않는다.
    scene.Create();
    CHECK(!scene.jobs.HasAsset(SecondBatchPath));
    CHECK((scene.prompts.asked == 4 && scene.jobs.HasSameOpenPackages()));

    // 메뉴를 연 화면이 사라졌으면 묻지 않는다.
    scene.commands.CreateFrom(FixedId(OtherLevelId), {});
    CHECK(scene.prompts.asked == 4);
}

// 열린 레벨을 고친 채 묶으면 먼저 저장을 묻는다.
TEST(MeshBatchCommands_CreateAsksToSaveTheOpenLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE((scene.ready && scene.jobs.scene.levels->Open(FixedId(OtherLevelId))));
    scene.Create();
    CHECK((scene.saving.asked == 0 && IsBatchOfOther(scene, BatchPath)));

    REQUIRE(!scene.jobs.scene.Spawn().IsNull());
    scene.saving.answer = SaveAnswer::Cancel;
    scene.Create(SecondBatchPath);
    CHECK((scene.saving.asked == 1 && !scene.jobs.HasAsset(SecondBatchPath)));

    scene.saving.answer = SaveAnswer::DontSave;
    scene.Create(SecondBatchPath);
    CHECK((scene.saving.asked == 2 && IsBatchOfOther(scene, SecondBatchPath)));
    CHECK(scene.jobs.scene.levels->IsDirty());

    // 다른 레벨을 묶을 때는 묻지 않는다.
    scene.Create("/Game/Maps/Main_Batch", MainLevelId);
    CHECK(scene.saving.asked == 2);
    CHECK(scene.jobs.scene.levels->IsOpen());
}

// 물음이 열린 동안 Tryout이 시작되면 만들지 않는다.
TEST(MeshBatchCommands_CreateStopsWhenATryoutStarts) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    scene.prompts.startsTryout = true;
    scene.Create();
    CHECK((scene.prompts.asked == 1 && !scene.jobs.HasAsset(BatchPath)));
    scene.Create();
    CHECK(scene.prompts.asked == 1);
}

TEST(MeshBatchCommands_UpdatesTheBatchesOfALevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    scene.Create();
    scene.Create(SecondBatchPath);
    REQUIRE((IsBatchOfOther(scene, BatchPath) && IsBatchOfOther(scene, SecondBatchPath)));
    const ContentHash first = scene.ContentOf(BatchPath);
    const ContentHash second = scene.ContentOf(SecondBatchPath);
    scene.commands.UpdateBatchesOf(FixedId(OtherLevelId));
    CHECK((scene.ContentOf(BatchPath) == first && scene.ContentOf(SecondBatchPath) == second));

    REQUIRE(AddMeshesToLevel(scene.jobs.scene, env, OtherLevelId, {TableMesh, ChairMesh}));
    REQUIRE(scene.jobs.Packages().CloseTemporary(scene.jobs.before.View()));
    scene.commands.UpdateBatchesOf(FixedId(OtherLevelId));
    CHECK((scene.ContentOf(BatchPath) != first && scene.ContentOf(SecondBatchPath) != second));
    CHECK((scene.saving.asked == 0 && scene.jobs.HasSameOpenPackages()));
}

// 원본인 열린 레벨이나 prefab을 고친 채면 저장을 먼저 묻는다.
TEST(MeshBatchCommands_RebuildAsksToSaveFirst) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE((scene.ready && scene.jobs.scene.levels->Open(FixedId(OtherLevelId))));
    scene.Create();
    const AssetId prefab = scene.IdOf(BatchPath);
    REQUIRE(!prefab.IsNull());
    scene.commands.RebuildPrefab(prefab);
    CHECK(scene.saving.asked == 0);

    REQUIRE(!scene.jobs.scene.Spawn().IsNull());
    scene.saving.answer = SaveAnswer::Save;
    scene.commands.RebuildPrefab(prefab);
    CHECK((scene.saving.asked == 1 && !scene.jobs.scene.levels->IsDirty()));

    editor::EditorAssetSession& session = scene.jobs.Session();
    REQUIRE((session.Packages().Open(prefab) && session.Packages().SetDirty(prefab, true)));
    scene.saving.answer = SaveAnswer::Cancel;
    scene.commands.RebuildPrefab(prefab);
    scene.commands.UpdateBatchesOf(FixedId(OtherLevelId));
    CHECK(scene.saving.asked == 3);
    REQUIRE(session.Packages().SetDirty(prefab, false));
}

TEST(MeshBatchCommands_RebuildsTheSelectedActors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE((scene.ready && scene.jobs.OpenMain()));
    CHECK(!scene.commands.HasSelectedActors());
    const ObjectHandle plain = scene.jobs.scene.Spawn();
    const ObjectHandle batch = scene.PlaceBatchActor();
    REQUIRE((!plain.IsNull() && !batch.IsNull()));
    const ObjectHandle mixed[] = {batch, plain};
    REQUIRE(scene.Select(mixed));
    CHECK(!scene.commands.HasSelectedActors());
    const editor::WorldDocument& document = *scene.jobs.scene.levels->Document();
    const usize records = document.History().UndoCount();
    scene.commands.RebuildSelectedActors();
    CHECK(document.History().UndoCount() == records);

    const ObjectHandle picked[] = {batch};
    REQUIRE(scene.Select(picked));
    CHECK(scene.commands.HasSelectedActors());
    const usize selected = document.History().UndoCount();
    scene.commands.RebuildSelectedActors();
    CHECK(document.History().UndoCount() == selected + 1);
    // 손으로 고친 것을 되돌리는 항목이라 내용이 같아도 다시 만든다.
    scene.commands.RebuildSelectedActors();
    CHECK(document.History().UndoCount() == selected + 2);

    scene.tryout.running = true;
    CHECK(!scene.commands.HasSelectedActors());
    scene.commands.RebuildSelectedActors();
    CHECK(document.History().UndoCount() == selected + 2);
}

TEST(MeshBatchCommands_UpdatesTheOpenLevel) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.commands.OpenLevelOffReason() == MeshBatchOffReason::NoLevel);
    scene.commands.UpdateOpenLevel();
    REQUIRE(scene.jobs.OpenMain());
    CHECK(scene.commands.OpenLevelOffReason() == MeshBatchOffReason::None);
    scene.tryout.running = true;
    CHECK(scene.commands.OpenLevelOffReason() == MeshBatchOffReason::Tryout);
    scene.tryout.running = false;

    REQUIRE(!scene.PlaceBatchActor().IsNull());
    const editor::WorldDocument& document = *scene.jobs.scene.levels->Document();
    const usize records = document.History().UndoCount();
    scene.commands.UpdateOpenLevel();
    CHECK(document.History().UndoCount() == records + 1);
    // 같으면 바꾸지 않는다.
    scene.commands.UpdateOpenLevel();
    CHECK(document.History().UndoCount() == records + 1);
    CHECK((scene.saving.asked == 0 && scene.jobs.HasSameOpenPackages()));

    scene.hasShell = false;
    CHECK(scene.commands.OpenLevelOffReason() == MeshBatchOffReason::NoLevel);
}

} // namespace mesh_batch_commands_tests_file

#endif
