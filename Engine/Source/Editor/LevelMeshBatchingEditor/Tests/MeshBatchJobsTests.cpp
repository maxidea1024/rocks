#include <Base/Compiler.h>

// 메뉴가 시키는 레벨 메시 묶기의 시험이다(Docs/Design/RocksStrata 58.6절 — 화면 없이): 새 prefab
// 만들기와 되돌리기, 만들지 못할 때 아무것도 남지 않음, 갱신과 억지, 실패 뒤 계속하기, 그만두기,
// 놓인 Actor 다시 묶기, 대상 모으기.
#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MeshBatchJobs.h"
#include "../Private/MeshBatchProgress.h"
#include "../Private/MeshBatchSummary.h"
#include "MeshBatchTestSupport.h"

#include <Base/InitializerList.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <EditorBackend/WorldEditing/MeshBatchActions.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <LevelMeshBatching/LevelMeshBatch.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <PrefabEditor/PrefabEditing.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace mesh_batch_jobs_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::AssetOperationReport;
using editor::CollectMeshBatchActors;
using editor::CollectUsedMeshBatches;
using editor::ComponentEditTarget;
using editor::EditorAssetSession;
using editor::IsMeshBatchActor;
using editor::MeshBatchJobs;
using editor::MeshBatchProgress;
using editor::MeshBatchSummary;
using editor_level_session_test::MainLevelId;
using editor_level_session_test::OtherLevelId;
using editor_level_session_test::UnknownId;
using mesh_batch_source_test::AddMeshesToLevel;
using mesh_batch_source_test::ChairMesh;
using mesh_batch_source_test::EditSavedLevel;
using mesh_batch_source_test::TableMesh;
using mesh_batch_test::BatchPath;
using mesh_batch_test::JobScene;
using mesh_batch_test::SecondBatchPath;

namespace {

// 들어간 묶음을 세고, 정한 수를 넘으면 그만둔다.
class CountingProgress final : public MeshBatchProgress {
public:
    explicit CountingProgress(int32 allowed) noexcept : allowed_(allowed) {
    }

    bool Enter(StringView name) noexcept override {
        CHECK(!name.IsEmpty());
        if (entered == allowed_) {
            return false;
        }

        ++entered;
        return true;
    }

    void Leave() noexcept override {
        ++left;
    }

    int32 entered = 0;
    int32 left = 0;

private:
    int32 allowed_;
};

} // namespace

// 만들기는 되돌리기 하나다. 되돌리면 prefab이 사라지고, 다시 하면 같은 id로 돌아온다.
TEST(MeshBatchJobs_CreatesAPrefabAsOneRecord) {
    AssetEnv env;
    REQUIRE(env.Ready());
    JobScene jobs(env);
    REQUIRE(jobs.ready);
    const AssetId made = jobs.Create();
    REQUIRE(!made.IsNull());
    CHECK(jobs.IsSummary(1, 0, 0));
    CHECK((jobs.summary.leftOut == 0 && !jobs.summary.cancelled));
    CHECK(FindMeshBatchSource(jobs.Session().Service().Index(), made) == FixedId(OtherLevelId));
    CHECK((jobs.HasAsset(BatchPath) && jobs.HasSameOpenPackages()));
    CHECK(jobs.Session().GroupDepth() == 0);

    AssetOperationReport report(env.allocator);
    REQUIRE(jobs.Session().Undo(report));
    CHECK(!jobs.HasAsset(BatchPath));
    CHECK(jobs.Session().Undo(report).Error() == ErrorCode::NotFound);
    REQUIRE(jobs.Session().Redo(report));
    CHECK(FindMeshBatchSource(jobs.Session().Service().Index(), made) == FixedId(OtherLevelId));
}

// 묶지 못하면 빈 prefab도 기록도 남지 않는다.
TEST(MeshBatchJobs_FailedCreateLeavesNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    JobScene jobs(env);
    REQUIRE(jobs.ready);
    CHECK(jobs.Create(BatchPath, MainLevelId).IsNull());
    CHECK(jobs.IsSummary(0, 0, 1));
    CHECK(jobs.summary.firstError == ErrorCode::InvalidArgument);
    CHECK(jobs.summary.firstFailure.View() == "Other_Batch");
    CHECK((!jobs.HasAsset(BatchPath) && jobs.HasSameOpenPackages()));
    CHECK(jobs.Session().History().PeekUndo() == nullptr);

    // 쓰고 있는 경로에는 만들지 않는다. 있던 에셋은 그대로다.
    const AssetId made = jobs.Create();
    REQUIRE(!made.IsNull());
    CHECK(jobs.Create().IsNull());
    CHECK((jobs.IsSummary(0, 0, 1) && jobs.summary.firstError == ErrorCode::AlreadyExists));
    CHECK((jobs.HasAsset(BatchPath) && !jobs.HasAsset(SecondBatchPath)));

    // 시작하기 전에 그만두면 실패도 아니다.
    CountingProgress progress(0);
    CHECK(
        jobs.Jobs(&progress).Create(FixedId(OtherLevelId), SecondBatchPath, jobs.summary).IsNull());
    CHECK((jobs.summary.cancelled && jobs.IsSummary(0, 0, 0)));
    CHECK((!jobs.HasAsset(SecondBatchPath) && progress.left == 0));
}

TEST(MeshBatchJobs_UpdatesChangedPrefabs) {
    AssetEnv env;
    REQUIRE(env.Ready());
    JobScene jobs(env);
    REQUIRE(jobs.ready);
    const AssetId prefabs[] = {jobs.Create(), jobs.Create(SecondBatchPath)};
    REQUIRE((!prefabs[0].IsNull() && !prefabs[1].IsNull()));
    jobs.Jobs().UpdatePrefabs(prefabs, false, jobs.summary);
    CHECK(jobs.IsSummary(0, 2, 0));
    jobs.Jobs().UpdatePrefabs(prefabs, true, jobs.summary);
    CHECK(jobs.IsSummary(2, 0, 0));

    REQUIRE(AddMeshesToLevel(jobs.scene, env, OtherLevelId, {TableMesh}));
    REQUIRE(jobs.Packages().CloseTemporary(jobs.before.View()));
    // 하나를 고친 뒤 그만두면 나머지는 그대로다.
    CountingProgress progress(1);
    jobs.Jobs(&progress).UpdatePrefabs(prefabs, false, jobs.summary);
    CHECK((jobs.summary.cancelled && jobs.IsSummary(1, 0, 0)));
    CHECK((progress.entered == 1 && progress.left == 1));
    jobs.Jobs().UpdatePrefabs(prefabs, false, jobs.summary);
    CHECK((jobs.IsSummary(1, 1, 0) && jobs.HasSameOpenPackages()));
}

// 묶음이 아닌 것이 섞여도 나머지를 계속한다.
TEST(MeshBatchJobs_ContinuesAfterAFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    JobScene jobs(env);
    REQUIRE(jobs.ready);
    const AssetId made = jobs.Create();
    REQUIRE(!made.IsNull());
    const AssetId prefabs[] = {FixedId(OtherLevelId), made, FixedId(MainLevelId)};
    jobs.Jobs().UpdatePrefabs(prefabs, true, jobs.summary);
    CHECK(jobs.IsSummary(1, 0, 2));
    CHECK(jobs.summary.firstError == ErrorCode::NotFound);
    CHECK(jobs.summary.firstFailure.View() == "Other");
}

TEST(MeshBatchJobs_RebuildsPlacedActors) {
    AssetEnv env;
    REQUIRE(env.Ready());
    JobScene jobs(env);
    REQUIRE((jobs.ready && jobs.OpenMain()));
    World& world = *jobs.scene.levels->GetWorld();
    editor::WorldDocument& document = *jobs.scene.levels->Document();
    const ObjectHandle plain = jobs.scene.Spawn();
    SpawnParams params;
    params.level = jobs.scene.levels->Level();
    const ObjectHandle actor =
        jobs.scene.levels->StructureCommands()
            .SpawnActor(jobs.scene.Header(), GeneratedType<LevelMeshBatchActor>::Id(), params)
            .created;
    REQUIRE((!plain.IsNull() && !actor.IsNull()));
    REQUIRE(world.With<LevelMeshBatchActor>(actor, [](LevelMeshBatchActor& value) noexcept {
        return value.sourceLevel.TryAssign(FixedId(OtherLevelId), StringView());
    }));

    Array<ObjectHandle> found(env.allocator);
    REQUIRE(CollectMeshBatchActors(world, found));
    CHECK((found.Size() == 1 && found[0] == actor));
    CHECK((IsMeshBatchActor(world, actor) && !IsMeshBatchActor(world, plain)));
    CHECK(!IsMeshBatchActor(world, ObjectHandle{}));

    const ComponentEditTarget target{.allocator = &env.allocator,
                                     .world = &world,
                                     .document = &document,
                                     .commands = &jobs.scene.levels->Commands(),
                                     .structure = &jobs.scene.levels->StructureCommands()};
    const usize records = document.History().UndoCount();
    const auto partCount = [&]() noexcept {
        auto count = world.With<Actor>(
            actor, [](Actor& value) noexcept { return value.Components().Size(); });
        return count ? count.Value() : usize{0};
    };
    const usize parts = partCount();
    jobs.Jobs().RebuildActors(target, found.View(), false, jobs.summary);
    CHECK((jobs.IsSummary(1, 0, 0) && partCount() == parts + 2));
    CHECK((document.History().UndoCount() == records + 1 && jobs.HasSameOpenPackages()));
    jobs.Jobs().RebuildActors(target, found.View(), false, jobs.summary);
    CHECK(jobs.IsSummary(0, 1, 0));
    CHECK(document.History().UndoCount() == records + 1);

    // 묶음 Actor가 아닌 것은 실패로 세고 나머지는 다시 묶는다.
    const ObjectHandle mixed[] = {plain, actor};
    jobs.Jobs().RebuildActors(target, mixed, true, jobs.summary);
    CHECK((jobs.IsSummary(1, 0, 1) && jobs.summary.firstError == ErrorCode::InvalidArgument));
    CHECK(!jobs.summary.firstFailure.IsEmpty());

    REQUIRE(document.History().Undo());
    REQUIRE(document.History().Undo());
    CHECK(partCount() == parts);
}

// 레벨에 놓은 묶음 prefab만 고른다. 레벨이 쓰는 다른 에셋은 뺀다.
TEST(MeshBatchJobs_FindsTheBatchesALevelUses) {
    AssetEnv env;
    REQUIRE(env.Ready());
    JobScene jobs(env);
    REQUIRE(jobs.ready);
    const AssetId made = jobs.Create();
    REQUIRE(!made.IsNull());
    auto levelHooks = RegisterLevelAssetHooks(jobs.scene.base.hooks);
    REQUIRE(levelHooks);
    REQUIRE(AddMeshesToLevel(jobs.scene, env, MainLevelId, {ChairMesh}));
    REQUIRE(EditSavedLevel(
        jobs.scene, env, MainLevelId, [&](EditorLevelWorld& world, ObjectHandle level) {
            PrefabPlacement placement(env.allocator);
            placement.instanceGuid = Guid{0x4d42504c41434544ull, 1};
            return placement.prefab.TryAssign(made, StringView()).IsOk() &&
                   SpawnPrefabPlacement(world.Placements(), level, placement).IsOk();
        }));
    REQUIRE(jobs.Packages().CloseTemporary(jobs.before.View()));

    const AssetIndex& index = jobs.Session().Service().Index();
    Array<AssetId> used(env.allocator);
    REQUIRE(CollectUsedMeshBatches(env.allocator, index, FixedId(MainLevelId), used));
    CHECK((used.Size() == 1 && used[0] == made));
    used.Clear();
    REQUIRE(CollectUsedMeshBatches(env.allocator, index, FixedId(OtherLevelId), used));
    REQUIRE(CollectUsedMeshBatches(env.allocator, index, FixedId(UnknownId), used));
    CHECK(used.IsEmpty());
}

} // namespace mesh_batch_jobs_tests_file

#endif
