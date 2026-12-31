#include <Base/Compiler.h>

// 레벨 메시 묶기 메뉴의 동작 시험이다(Docs/Design/RocksStrata 58.6절): 항목이 있는 때, 경로와 저장
// 물음, 물음 뒤에 상태가 바뀐 때, 갱신과 다시 만들기, 열린 레벨.
#if ROCKS_WITH_EDITOR_DATA

#include "MeshBatchCommandsTestSupport.h"

#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelMeshBatching/LevelMeshBatch.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabAsset.h>

using namespace rocks;

namespace mesh_batch_commands_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::MeshBatchOffReason;
using editor_level_session_test::MainLevelId;
using editor_level_session_test::OtherLevelId;
using mesh_batch_source_test::AddMeshesToLevel;
using mesh_batch_source_test::ChairMesh;
using mesh_batch_source_test::EditSavedLevel;
using mesh_batch_source_test::SourceContext;
using mesh_batch_source_test::TableMesh;
using mesh_batch_test::BatchPath;
using mesh_batch_test::CommandScene;
using mesh_batch_test::SaveAnswer;
using mesh_batch_test::SecondBatchPath;

namespace {

constexpr StringView MainBatchPath = "/Game/Maps/Main_Batch";
constexpr uint64 EngineLevelId = 5771;
constexpr StringView EngineLevelPath = "/Engine/Maps/House";
constexpr uint64 EngineBatchId = 5772;
constexpr StringView EngineBatchPath = "/Engine/Maps/House_Batch";
constexpr StringView GameHousePath = "/Game/House_Batch";

// 저장된 Main 레벨에 Other 레벨을 놓는다.
bool PlaceOtherInMain(CommandScene& scene, AssetEnv& env) noexcept {
    return EditSavedLevel(
        scene.jobs.scene, env, MainLevelId, [&](EditorLevelWorld& opened, ObjectHandle level) {
            World& world = opened.Get();
            SpawnParams params;
            params.level = level;
            auto placed = world.SpawnActor<LevelInstanceActor>(params);
            if (!placed) {
                return false;
            }

            auto chosen =
                world.With<LevelInstanceActor>(placed.Value(), [](LevelInstanceActor& actor) {
                    return actor.level.TryAssign(FixedId(OtherLevelId), StringView()).IsOk();
                });
            return chosen && chosen.Value();
        });
}

// 엔진 콘텐츠에 레벨과 그 레벨을 묶은 prefab을 만든다.
bool MakeEngineBatch(CommandScene& scene, AssetEnv& env) noexcept {
    auto& base = scene.jobs.scene.base;
    auto path = ParseLogicalPath(env.allocator, EngineBatchPath);
    if (!path || !scene.jobs.scene.MakeLevel(env, EngineLevelPath, EngineLevelId) ||
        !AddMeshesToLevel(scene.jobs.scene, env, EngineLevelId, {ChairMesh})) {
        return false;
    }

    auto scope = base.session.BeginWrite();
    if (!scope || !base.session.Packages().Create(path.Value(), GeneratedType<PrefabAsset>::Id(),
                                                  FixedId(EngineBatchId))) {
        return false;
    }

    LevelMeshBatchInput input;
    input.sourceLevel = FixedId(EngineLevelId);
    input.prefab = FixedId(EngineBatchId);
    input.types = &env.types;
    input.names = &env.names;
    input.context = SourceContext;
    MeshBatchReport report(env.allocator);
    return SaveLevelMeshBatch(env.allocator, base.session.Packages(), scope.Value().Lock(), input,
                              report)
        .IsOk();
}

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

// 물음이 열린 채 명령이 사라지면 그 뒤의 답은 아무것도 하지 않는다.
TEST(MeshBatchCommands_LateAnswersDoNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    {
        CommandScene scene(env);
        REQUIRE(scene.ready);
        scene.prompts.holds = true;
        scene.Create();
        REQUIRE(scene.prompts.held.IsBound());
        scene.kept.Reset();
        scene.prompts.held.Execute(BatchPath);
        CHECK(!scene.jobs.HasAsset(BatchPath));
    }

    CommandScene scene(env);
    REQUIRE((scene.ready && scene.jobs.scene.levels->Open(FixedId(OtherLevelId))));
    REQUIRE(!scene.jobs.scene.Spawn().IsNull());
    scene.saving.holds = true;
    scene.Create();
    REQUIRE((scene.saving.asked == 1 && scene.saving.held.IsBound()));
    scene.kept.Reset();
    scene.saving.held.Execute();
    CHECK(!scene.jobs.HasAsset(BatchPath));
}

// 갱신과 다시 만들기의 저장 물음도 같다.
TEST(MeshBatchCommands_LateSavingAnswersDoNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE((scene.ready && scene.jobs.OpenMain()));
    scene.Create();
    const ObjectHandle picked[] = {scene.PlaceBatchActor()};
    REQUIRE((!picked[0].IsNull() && scene.Select(picked)));
    const AssetId prefab = scene.IdOf(BatchPath);
    REQUIRE((!prefab.IsNull() && scene.SetDirty(FixedId(OtherLevelId), true)));
    const editor::WorldDocument& document = *scene.jobs.scene.levels->Document();
    const usize records = document.History().UndoCount();
    const ContentHash content = scene.ContentOf(BatchPath);

    scene.saving.holds = true;
    mesh_batch_test::ScriptedSaving::Continuation late[4];
    scene.commands.UpdateBatchesOf(FixedId(OtherLevelId));
    late[0] = Move(scene.saving.held);
    scene.commands.RebuildPrefab(prefab);
    late[1] = Move(scene.saving.held);
    scene.commands.RebuildSelectedActors();
    late[2] = Move(scene.saving.held);
    scene.commands.UpdateOpenLevel();
    late[3] = Move(scene.saving.held);
    REQUIRE(scene.saving.asked == 4);

    REQUIRE(scene.SetDirty(FixedId(OtherLevelId), false));
    scene.kept.Reset();
    for (const auto& answer : late) {
        REQUIRE(answer.IsBound());
        answer.Execute();
    }

    CHECK((document.History().UndoCount() == records && scene.ContentOf(BatchPath) == content));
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
    scene.Create(MainBatchPath, MainLevelId);
    CHECK(scene.saving.asked == 2);
    CHECK(scene.jobs.scene.levels->IsOpen());
    // Main에는 묶을 메시가 없어 아무것도 남지 않는다.
    CHECK(!scene.jobs.HasAsset(MainBatchPath));
}

// 묶을 레벨 안에 놓인 레벨을 고친 채여도 저장을 묻는다.
TEST(MeshBatchCommands_NestedEditsAskToSave) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE(scene.ready);
    auto levelHooks = RegisterLevelAssetHooks(scene.jobs.scene.base.hooks);
    REQUIRE((levelHooks && PlaceOtherInMain(scene, env)));
    REQUIRE(scene.jobs.Packages().CloseTemporary(scene.jobs.before.View()));
    REQUIRE(scene.jobs.scene.levels->Open(FixedId(OtherLevelId)));
    scene.Create(MainBatchPath, MainLevelId);
    const AssetId prefab = scene.IdOf(MainBatchPath);
    REQUIRE((!prefab.IsNull() && scene.saving.asked == 0));

    REQUIRE(!scene.jobs.scene.Spawn().IsNull());
    scene.saving.answer = SaveAnswer::Cancel;
    scene.Create(SecondBatchPath, MainLevelId);
    CHECK((scene.saving.asked == 1 && !scene.jobs.HasAsset(SecondBatchPath)));
    scene.commands.RebuildPrefab(prefab);
    CHECK(scene.saving.asked == 2);
    scene.commands.UpdateBatchesOf(FixedId(MainLevelId));
    CHECK(scene.saving.asked == 3);
}

// 엔진 콘텐츠의 묶음은 고치지 않는다. 엔진 레벨은 게임 콘텐츠에 묶는다.
TEST(MeshBatchCommands_LeavesEngineBatchesAlone) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE((scene.ready && MakeEngineBatch(scene, env)));
    const AssetId prefab[] = {FixedId(EngineBatchId)};
    CHECK(FindMeshBatchSource(scene.jobs.Session().Service().Index(), prefab[0]) ==
          FixedId(EngineLevelId));
    CHECK(scene.commands.PrefabToRebuild(prefab).IsNull());
    CHECK(!scene.commands.HasBatchesOf(FixedId(EngineLevelId)));

    scene.Create(GameHousePath, EngineLevelId);
    CHECK((scene.prompts.folder.View() == "/Game" && scene.prompts.name.View() == "House_Batch"));
    REQUIRE(scene.jobs.HasAsset(GameHousePath));
    CHECK(scene.commands.HasBatchesOf(FixedId(EngineLevelId)));
    const ContentHash engine = scene.ContentOf(EngineBatchPath);
    const ContentHash game = scene.ContentOf(GameHousePath);
    REQUIRE(AddMeshesToLevel(scene.jobs.scene, env, EngineLevelId, {TableMesh}));
    REQUIRE(scene.jobs.Packages().CloseTemporary(scene.jobs.before.View()));
    scene.commands.UpdateBatchesOf(FixedId(EngineLevelId));
    CHECK((scene.ContentOf(EngineBatchPath) == engine && scene.ContentOf(GameHousePath) != game));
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

    REQUIRE(scene.SetDirty(prefab, true));
    scene.saving.answer = SaveAnswer::Cancel;
    scene.commands.RebuildPrefab(prefab);
    scene.commands.UpdateBatchesOf(FixedId(OtherLevelId));
    CHECK(scene.saving.asked == 3);
    REQUIRE(scene.SetDirty(prefab, false));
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

// 놓인 묶음 Actor의 원본을 고친 채면 저장을 먼저 묻는다.
TEST(MeshBatchCommands_ActorsAskToSaveTheirSources) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CommandScene scene(env);
    REQUIRE((scene.ready && scene.jobs.OpenMain()));
    const ObjectHandle picked[] = {scene.PlaceBatchActor()};
    REQUIRE((!picked[0].IsNull() && scene.Select(picked)));
    REQUIRE(scene.SetDirty(FixedId(OtherLevelId), true));
    const editor::WorldDocument& document = *scene.jobs.scene.levels->Document();
    const usize records = document.History().UndoCount();
    scene.saving.answer = SaveAnswer::Cancel;
    scene.commands.RebuildSelectedActors();
    scene.commands.UpdateOpenLevel();
    CHECK((scene.saving.asked == 2 && document.History().UndoCount() == records));

    // 열린 레벨만 고친 채면 묻지 않는다.
    REQUIRE(scene.SetDirty(FixedId(OtherLevelId), false));
    scene.commands.RebuildSelectedActors();
    CHECK((scene.saving.asked == 2 && document.History().UndoCount() == records + 1));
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
