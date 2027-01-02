#include <LevelMeshBatching/Tests/MeshBatchTestScene.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <Hlod/HlodActor.generated.h>
#include <Hlod/HlodActor.h>
#include <Hlod/HlodModule.h>
#include <HlodBuild/DeleteHlodStaleAssets.h>
#include <HlodBuild/HlodDataValues.h>
#include <HlodBuild/HlodLevelDraft.h>
#include <HlodBuild/PublishHlodData.h>
#include <LevelAssets/LevelHlodData.generated.h>
#include <LevelAssets/LevelHlodData.h>
#include <Object/ObjectRegistry.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

// HLOD 레벨의 저장부터 확정과 지우기까지의 시험이다(Docs/Design/Hlod 3.6절).
namespace rocks::mesh_batch_test::publish_hlod_level_file {

namespace {

constexpr ContextId DraftContext{0x484c4f44ull, 1};
constexpr ContextId ServiceContext{0x484c4f44ull, 2};
constexpr ContextId ReaderContext{0x484c4f44ull, 3};
constexpr uint64 LayerAsset = 5961;
constexpr Guid FirstCell{98, 1};
constexpr Guid SecondCell{98, 2};
constexpr Guid FirstPublish{98, 11};
constexpr Guid SecondPublish{98, 12};
constexpr int32 CellSize = 12800;
constexpr int32 LoadingRange = 76800;

struct LevelScene : MeshBatchScene {
    explicit LevelScene(const char* name) noexcept
        : MeshBatchScene(name), target(scene.env.allocator) {
        // 자리는 파일이 있는 레벨에만 정한다.
        ready = ready && RegisterHlodTypes(scene.env.modules).IsOk() &&
                scene.set->Save(FixedId(LevelId), scene.lock, EditorSaveOptions{}).IsOk() &&
                Resolve();
    }

    Allocator& GetAllocator() noexcept {
        return scene.env.allocator;
    }

    bool Resolve() noexcept {
        return ResolveHlodPublishTarget(GetAllocator(), *scene.set, FixedId(LevelId), target)
            .IsOk();
    }

    EditorLevelWorldDesc Desc() noexcept {
        EditorLevelWorldDesc desc;
        desc.packages = scene.set.Get();
        desc.types = &scene.env.types;
        desc.names = &scene.env.names;
        desc.name = "HlodLevel";
        desc.context = DraftContext;
        return desc;
    }

    static Guid Entity(const Guid& cell) noexcept {
        return HlodActorEntityId(FixedId(LayerAsset), cell);
    }

    // cell의 대신을 넣는다. 인스턴스 수로 어느 굽기의 것인지 가린다.
    bool Put(HlodLevelDraft& draft, const Guid& cell, usize count) noexcept {
        HlodOutputComponent output(GetAllocator());
        output.shape = HlodOutputShape::Instances;
        output.mesh = FixedId(ChairMesh);
        for (usize index = 0; index < count; ++index) {
            if (!output.instances.TryPushBack(Mat4d::Identity())) {
                return false;
            }
        }

        HlodActorRequest request;
        request.entity = Entity(cell);
        request.components = Span<const HlodOutputComponent>(&output, 1);
        return draft.Put(request).IsOk();
    }

    // cell의 대신이 그리는 인스턴스 수다. 없으면 0이다.
    static int32 Instances(HlodLevelDraft& draft, const Guid& cell) noexcept {
        World& world = draft.GetWorld();
        const ObjectHandle actor = draft.Find(Entity(cell));
        if (actor.IsNull()) {
            return 0;
        }

        auto mesh = world.Objects().FindChild(world.Access(), actor, "Mesh_0");
        if (!mesh) {
            return 0;
        }

        auto count = world.With<InstancedStaticMeshComponent>(
            mesh.Value(),
            [](InstancedStaticMeshComponent& value) noexcept { return value.GetInstanceCount(); });
        return count ? count.Value() : 0;
    }

    bool AddCell(HlodDataValues& values, const Guid& cell) noexcept {
        HlodCellRecord source(GetAllocator());
        source.cell = cell;
        HlodActorRecord actor(GetAllocator());
        actor.sourceCell = cell;
        actor.entity = Entity(cell);
        return source.name.TryAssign("Cell") && actor.layer.TryAssign(FixedId(LayerAsset), "") &&
               values.cells.TryPushBack(Move(source)) && values.actors.TryPushBack(Move(actor));
    }

    bool AddGrid(HlodDataValues& values) noexcept {
        auto name = scene.env.names.TryIntern("Main:Far");
        auto source = scene.env.names.TryIntern("Main");
        if (!name || !source) {
            return false;
        }

        HlodGridRecord grid;
        grid.grid.name = name.Value();
        grid.grid.cellSize = CellSize;
        grid.grid.loadingRange = LoadingRange;
        grid.sourceGrid = source.Value();
        grid.sourceLoadingRange = LoadingRange;
        return values.grids.TryPushBack(grid).IsOk();
    }

    Result<void> Commit(const HlodDataValues& values) noexcept {
        return CommitHlodData(GetAllocator(), *scene.set, scene.lock, target, values);
    }

    // 저장된 자료를 연다. 부른 쪽이 CloseData로 닫는다.
    const LevelHlodData* OpenData() noexcept {
        auto package = scene.set->Open(target.data);
        if (!package) {
            return nullptr;
        }

        ObjectRegistry& registry = scene.set->Registry();
        auto object = registry.FindChild(scene.set->Access(), package.Value(), "");
        if (!object) {
            return nullptr;
        }

        auto borrowed = registry.Resolve<LevelHlodData>(scene.set->Access(), object.Value());
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    void CloseData() noexcept {
        CHECK(scene.set->Close(target.data));
    }

    HlodPublishTarget target;
};

} // namespace

TEST(HlodLevelDraft_KeepsWhatIsNotBakedAgain) {
    LevelScene scene("hlod-draft-keeps");
    REQUIRE(scene.ready);
    AssetId first;
    {
        HlodLevelDraft draft(scene.GetAllocator());
        REQUIRE(draft.Open(scene.Desc(), AssetId{}));
        CHECK(!draft.Open(scene.Desc(), AssetId{}));
        REQUIRE(scene.Put(draft, FirstCell, 1) && scene.Put(draft, SecondCell, 2));
        auto saved = draft.Save(scene.scene.lock, scene.target);
        REQUIRE(saved);
        first = saved.Value();
    }

    HlodLevelDraft draft(scene.GetAllocator());
    REQUIRE(draft.Open(scene.Desc(), first));
    CHECK(LevelScene::Instances(draft, FirstCell) == 1);
    CHECK(LevelScene::Instances(draft, SecondCell) == 2);
    // 같은 entity로 갈아 끼우고 나머지는 지운다.
    REQUIRE(scene.Put(draft, SecondCell, 3));
    CHECK(LevelScene::Instances(draft, SecondCell) == 3);
    const Guid kept[] = {LevelScene::Entity(SecondCell)};
    REQUIRE(draft.Retain(Span<const Guid>(kept)));
    CHECK(draft.Find(LevelScene::Entity(FirstCell)).IsNull());
    auto second = draft.Save(scene.scene.lock, scene.target);
    REQUIRE(second);
    CHECK(!(second.Value() == first));

    // 앞 레벨의 파일은 그대로다.
    auto oldEntry = scene.scene.project.index.FindById(first);
    auto newEntry = scene.scene.project.index.FindById(second.Value());
    REQUIRE(oldEntry && newEntry);
    CHECK(oldEntry.Value()->path.View().EndsWith("/Level_A"));
    CHECK(newEntry.Value()->path.View().EndsWith("/Level_B"));
    EditorLevelWorld reader(scene.GetAllocator());
    EditorLevelWorldDesc desc = scene.Desc();
    desc.context = ReaderContext;
    REQUIRE(reader.Open(desc));
    REQUIRE(reader.OpenLevelDetached(first, nullptr));
    CHECK(!reader.Get().FindActorByEntityId(LevelScene::Entity(FirstCell)).IsNull());
}

TEST(HlodLevelDraft_StartsEmptyWithoutThePreviousLevel) {
    LevelScene scene("hlod-draft-missing");
    REQUIRE(scene.ready);
    HlodLevelDraft draft(scene.GetAllocator());
    REQUIRE(draft.Open(scene.Desc(), FixedId(LayerAsset)));
    CHECK(!draft.Level().IsNull());
    REQUIRE(scene.Put(draft, FirstCell, 1));
    CHECK(draft.Save(scene.scene.lock, scene.target));
}

TEST(PublishHlodData_LinksOnceAndCommits) {
    LevelScene scene("hlod-publish-commit");
    REQUIRE(scene.ready);
    REQUIRE(scene.target.isNewData && !scene.target.isLinked);
    REQUIRE(LinkHlodData(scene.GetAllocator(), *scene.scene.set, scene.scene.lock, scene.target));
    CHECK(!scene.target.isNewData && scene.target.isLinked);
    // 다시 정해도 같은 자료고, 더 할 일이 없다.
    REQUIRE(scene.Resolve());
    CHECK(!scene.target.isNewData && scene.target.isLinked);
    REQUIRE(LinkHlodData(scene.GetAllocator(), *scene.scene.set, scene.scene.lock, scene.target));
    const LevelHlodData* data = scene.OpenData();
    REQUIRE(data != nullptr);
    CHECK(data->publishId == Guid{} && data->actors.IsEmpty());

    HlodDataValues values(scene.GetAllocator());
    values.publishId = FirstPublish;
    REQUIRE(scene.AddGrid(values) && scene.AddCell(values, FirstCell));
    // 열려 있는 자료는 고치지 않는다.
    CHECK(BatchErrorOf(scene.Commit(values)) == ErrorCode::Busy);
    scene.CloseData();

    HlodLevelDraft draft(scene.GetAllocator());
    REQUIRE(draft.Open(scene.Desc(), AssetId{}) && scene.Put(draft, FirstCell, 1));
    auto level = draft.Save(scene.scene.lock, scene.target);
    REQUIRE(level);
    values.hlodLevel = level.Value();
    REQUIRE(scene.Commit(values));
    data = scene.OpenData();
    REQUIRE(data != nullptr);
    CHECK(data->publishId == FirstPublish && data->hlodLevel.asset == level.Value());
    CHECK(data->grids.Size() == 1 && data->cells.Size() == 1);
    REQUIRE(data->actors.Size() == 1);
    CHECK(data->actors[0].entity == LevelScene::Entity(FirstCell));
    scene.CloseData();
}

TEST(PublishHlodData_RefusesWrongValues) {
    LevelScene scene("hlod-publish-wrong");
    REQUIRE(scene.ready);
    REQUIRE(LinkHlodData(scene.GetAllocator(), *scene.scene.set, scene.scene.lock, scene.target));
    HlodDataValues values(scene.GetAllocator());
    values.publishId = FirstPublish;
    // 격자가 없는 대신이다.
    REQUIRE(scene.AddCell(values, FirstCell));
    CHECK(BatchErrorOf(scene.Commit(values)) == ErrorCode::CorruptData);
    REQUIRE(scene.AddGrid(values));
    values.hlodLevel = FixedId(LayerAsset);
    CHECK(BatchErrorOf(scene.Commit(values)) == ErrorCode::NotFound);

    const LevelHlodData* data = scene.OpenData();
    REQUIRE(data != nullptr);
    CHECK(data->publishId == Guid{} && data->cells.IsEmpty());
    scene.CloseData();
}

TEST(PublishHlodData_ReadsWhatWasCommitted) {
    LevelScene scene("hlod-publish-read");
    REQUIRE(scene.ready);
    HlodDataValues read(scene.GetAllocator());
    // 파일이 없으면 빈 값이다.
    REQUIRE(ReadHlodData(scene.GetAllocator(), *scene.scene.set, scene.target, read));
    CHECK((read.publishId == Guid{} && read.actors.IsEmpty()));

    REQUIRE(LinkHlodData(scene.GetAllocator(), *scene.scene.set, scene.scene.lock, scene.target));
    HlodDataValues values(scene.GetAllocator());
    values.publishId = FirstPublish;
    REQUIRE(scene.AddGrid(values) && scene.AddCell(values, FirstCell));
    values.actors[0].key.bytes[0] = 7;
    {
        // 대신이 있는 자료는 그것을 담은 레벨도 가리킨다.
        HlodLevelDraft draft(scene.GetAllocator());
        REQUIRE(draft.Open(scene.Desc(), AssetId{}) && scene.Put(draft, FirstCell, 1));
        auto level = draft.Save(scene.scene.lock, scene.target);
        REQUIRE(level);
        values.hlodLevel = level.Value();
    }

    REQUIRE(scene.Commit(values));
    REQUIRE(ReadHlodData(scene.GetAllocator(), *scene.scene.set, scene.target, read));
    CHECK((read.publishId == FirstPublish && read.hlodLevel == values.hlodLevel));
    REQUIRE((read.grids.Size() == 1 && read.cells.Size() == 1 && read.actors.Size() == 1));
    CHECK(read.grids[0].sourceLoadingRange == LoadingRange);
    CHECK(read.cells[0].name.View() == "Cell");
    CHECK(read.actors[0].entity == LevelScene::Entity(FirstCell));
    CHECK(read.actors[0].layer.asset == FixedId(LayerAsset));
    CHECK(read.actors[0].key == values.actors[0].key);
    CHECK(scene.scene.set->Find(scene.target.data) == nullptr);
}

TEST(PublishHlodData_DeletesWhatIsNoLongerListed) {
    LevelScene scene("hlod-publish-delete");
    REQUIRE(scene.ready);
    REQUIRE(LinkHlodData(scene.GetAllocator(), *scene.scene.set, scene.scene.lock, scene.target));
    AssetId levels[2];
    const Guid publishes[] = {FirstPublish, SecondPublish};
    for (usize index = 0; index < 2; ++index) {
        HlodLevelDraft draft(scene.GetAllocator());
        REQUIRE(draft.Open(scene.Desc(), levels[0]) && scene.Put(draft, FirstCell, index + 1));
        auto saved = draft.Save(scene.scene.lock, scene.target);
        REQUIRE(saved);
        levels[index] = saved.Value();
        HlodDataValues values(scene.GetAllocator());
        values.publishId = publishes[index];
        values.hlodLevel = levels[index];
        REQUIRE(scene.AddGrid(values) && scene.AddCell(values, FirstCell));
        REQUIRE(scene.Commit(values));
    }

    AssetServiceConfig config;
    config.packages = Config(scene.scene.env, scene.scene.project);
    config.packages.hooks = &scene.scene.hooks;
    config.packages.registryContext = ServiceContext;
    config.useCache = false;
    AssetService service(scene.GetAllocator(), scene.scene.project.layout, config);
    REQUIRE(service.Initialize());
    Array<HlodUndeletedAsset> undeleted(scene.GetAllocator());
    REQUIRE(DeleteHlodStaleAssets(scene.GetAllocator(), service, scene.scene.lock,
                                  scene.target.data, {}, undeleted));
    CHECK(undeleted.IsEmpty());
    CHECK(!service.Index().FindById(levels[0]));
    CHECK(service.Index().FindById(levels[1]));
    CHECK(service.Index().FindById(scene.target.data));
}

} // namespace rocks::mesh_batch_test::publish_hlod_level_file
