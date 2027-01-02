#include <LevelMeshBatching/Tests/MeshBatchTestScene.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/Tests/AssetDatabaseTestSupport.h>
#include <AssetRuntime/AssetBoundsExtension.h>
#include <Hlod/HlodLayerAsset.generated.h>
#include <Hlod/HlodLayerAsset.h>
#include <Hlod/HlodModule.h>
#include <HlodBuild/DeleteLevelHlod.h>
#include <HlodBuild/HlodDataValues.h>
#include <HlodBuild/HlodInstancesBuilder.h>
#include <HlodBuild/HlodLevelBake.h>
#include <HlodBuild/PublishHlodData.h>
#include <HlodBuild/StaticMeshSourceConverter.h>
#include <HlodBuildInterface/HlodBuilderTable.h>
#include <HlodBuildInterface/HlodSourceTable.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <TargetProfiles/TargetProfile.h>
#include <TargetProfiles/TargetProfiles.module.generated.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

// 저장된 레벨 하나를 모으기부터 확정까지 굽는 시험이다(Docs/Design/Hlod 3.2–3.6절).
namespace rocks::mesh_batch_test::hlod_level_bake_file {

namespace {

constexpr uint64 AuthorSalt = 99;
constexpr uint64 BakeLayer = 6001;
// 프로젝트에 없는 메시다.
constexpr uint64 BakeLostMesh = 6002;
constexpr ContextId BakeServiceContext{0x484c4f44ull, 41};
constexpr ContextId BakeWorldContext{0x484c4f44ull, 42};
constexpr ContextId BakeDraftContext{0x484c4f44ull, 43};
constexpr int32 BakeCellSize = 1000;
constexpr int32 BakeRange = 2000;
// 셀 둘에 나뉘어 들고 HLOD 셀도 둘이 되는 거리다.
constexpr double FarX = 20500.0;

Result<bool> ReadLevelBakeBox(Allocator&, ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                              Box<double>& box) noexcept {
    box = Box<double>(Vec3d(-10.0, -10.0, -10.0), Vec3d(10.0, 10.0, 10.0));
    return Result<bool>::Success(true);
}

constexpr AssetBoundsHook LevelBakeBoundsHook{&ReadLevelBakeBox};

struct BakeScene : MeshBatchScene {
    explicit BakeScene(const char* name) noexcept
        : MeshBatchScene(name), jobs(name), profile(scene.env.allocator),
          builders(scene.env.allocator), converter(GeneratedType<StaticMeshComponent>::Id()),
          sources(scene.env.allocator) {
        AssetTypeHooks hooks;
        hooks.extension = &LevelBakeBoundsHook;
        hooks.extensionKind = AssetBoundsExtension;
        auto registered = scene.hooks.Register(GeneratedType<StaticMesh>::Id(), hooks);
        if (registered) {
            bounds = Move(registered.Value());
        }

        ready = ready && jobs.made && bounds.IsActive() &&
                RegisterHlodTypes(scene.env.modules).IsOk() &&
                generated::TargetProfiles::RegisterModuleTypes(scene.env.modules).IsOk() &&
                builders.Add(instances).IsOk() && sources.Add(converter).IsOk() &&
                Create("/Game/Hlod/Near", GeneratedType<HlodLayerAsset>::Id(), BakeLayer) &&
                Create("/Game/Meshes/Chair", GeneratedType<StaticMesh>::Id(), ChairMesh);
    }

    Allocator& GetAllocator() noexcept {
        return scene.env.allocator;
    }

    bool Create(StringView path, TypeId type, uint64 id) noexcept {
        auto logical = ParseLogicalPath(GetAllocator(), path);
        return logical && scene.set->Create(logical.Value(), type, FixedId(id)).IsOk() &&
               scene.set->Save(FixedId(id), scene.lock, EditorSaveOptions{}).IsOk();
    }

    // 멀리 떨어진 의자 둘이 있는 레벨을 저장한다. 먼 쪽은 farMesh다.
    bool SaveLevelWithChairs(bool streams, uint64 farMesh = ChairMesh,
                             AssetId layer = FixedId(BakeLayer)) noexcept {
        LevelAuthor author(scene, LevelId, LevelPath, AuthorSalt);
        if (!author.ready) {
            return false;
        }

        author.Mesh(ChairMesh, At(500.0, 500.0, 0.0));
        author.Mesh(farMesh, At(FarX, 500.0, 0.0));
        auto set = author.GetWorld().WithWorldSettings<WorldSettings>(
            [&](WorldSettings& settings) noexcept {
                settings.streaming.enabled = streams;
                settings.streaming.mainGrid.cellSize = BakeCellSize;
                settings.streaming.mainGrid.loadingRange = BakeRange;
                return settings.streaming.defaultHlodLayer.TryAssign(layer, StringView());
            });
        return set && author.Save();
    }

    asset_database_test::TempProject jobs;
    AssetTypeHookRegistration bounds;
    TargetProfile profile;
    HlodInstancesBuilder instances;
    HlodBuilderTable builders;
    StaticMeshSourceConverter converter;
    HlodSourceTable sources;
};

// 명령처럼 새로 연 에셋 서비스와 World에서 굽는다.
struct BakePass {
    explicit BakePass(BakeScene& owner) noexcept
        : owner(owner), service(owner.GetAllocator(), owner.scene.project.layout, Settings(owner)),
          world(owner.GetAllocator()) {
        if (!service.Initialize() || !world.Open(WorldDesc("HlodSource", BakeWorldContext))) {
            return;
        }

        auto opened = world.OpenLevel(FixedId(LevelId), true, nullptr);
        if (!opened || opened.Value().readOnly) {
            return;
        }

        level = opened.Value().level;
        auto made = UniquePtr<HlodLevelBake>::TryMake(
            owner.GetAllocator(), owner.GetAllocator(),
            HlodLevelBakeDesc{service, owner.scene.project.files, world.Get(), opened.Value().level,
                              FixedId(LevelId), owner.sources, owner.builders, owner.profile,
                              platform::PhysicalFileSystem(), owner.jobs.Root(),
                              WorldDesc("HlodLevel", BakeDraftContext)});
        if (!made) {
            return;
        }

        bake = Move(made.Value());
        ready = true;
    }

    static AssetServiceConfig Settings(BakeScene& owner) noexcept {
        AssetServiceConfig config;
        config.packages = Config(owner.scene.env, owner.scene.project);
        config.packages.hooks = &owner.scene.hooks;
        config.packages.registryContext = BakeServiceContext;
        config.useCache = false;
        return config;
    }

    EditorLevelWorldDesc WorldDesc(StringView name, ContextId context) noexcept {
        EditorLevelWorldDesc desc;
        desc.packages = &service.Packages();
        desc.types = &owner.scene.env.types;
        desc.names = &owner.scene.env.names;
        desc.name = name;
        desc.context = context;
        return desc;
    }

    // 모두 expected로 마치고 확정한다.
    bool Finish(HlodStandInOutcome expected) noexcept {
        return Finish(HlodJobChoice(owner.GetAllocator()), expected, expected);
    }

    // 고른 대신은 chosen으로, 나머지는 rest로 마치고 확정한다.
    bool Finish(const HlodJobChoice& choice, HlodStandInOutcome chosen,
                HlodStandInOutcome rest) noexcept {
        auto refusal = bake->Collect();
        if (!refusal || refusal.Value() != HlodBakeRefusal::None) {
            return false;
        }

        refusal = bake->Open(owner.scene.lock, choice, false);
        if (!refusal || refusal.Value() != HlodBakeRefusal::None) {
            return false;
        }

        for (uint32 index = 0; index < bake->Run().Count(); ++index) {
            HlodStandInFailure failure(owner.GetAllocator());
            auto outcome = bake->Run().Step(index, failure);
            const HlodDataValues& data = bake->Plan().data;
            const bool isChosen = choice.Includes(data.actors[index].stage, CellName(index),
                                                  data.actors[index].layer.asset);
            if (!outcome || outcome.Value() != (isChosen ? chosen : rest)) {
                return false;
            }
        }

        Array<HlodUndeletedAsset> undeleted(owner.GetAllocator());
        return bake->Publish(owner.scene.lock, undeleted) && undeleted.IsEmpty();
    }

    // 가까운 셀에 의자를 하나 더하고 레벨을 저장한다.
    bool AddChair() noexcept {
        World& edited = world.Get();
        auto actor =
            edited.SpawnActor<StaticMeshActor>(SpawnParams::At(At(600.0, 500.0, 0.0), level));
        if (!actor) {
            return false;
        }

        auto set = edited.With<StaticMeshComponent>(
            RootOf(edited, actor.Value()), [&](StaticMeshComponent& value) noexcept {
                return value.SetStaticMesh(MeshRef(owner.GetAllocator(), ChairMesh));
            });
        return set && edited.Settle() &&
               SaveLevel(owner.GetAllocator(), service.Packages(), owner.scene.lock, edited, level,
                         FixedId(LevelId))
                   .IsOk();
    }

    // index번째 대신이 대신하는 셀의 이름이다.
    StringView CellName(uint32 index) const noexcept {
        const HlodDataValues& data = bake->Plan().data;
        for (const HlodCellRecord& cell : data.cells) {
            if (cell.cell == data.actors[index].sourceCell) {
                return cell.name.View();
            }
        }

        return StringView();
    }

    BakeScene& owner;
    AssetService service;
    EditorLevelWorld world;
    ObjectHandle level;
    UniquePtr<HlodLevelBake> bake;
    bool ready = false;
};

} // namespace

TEST(HlodLevelBake_BakesPublishesAndReuses) {
    BakeScene scene("hlod-level-bake");
    REQUIRE((scene.ready && scene.SaveLevelWithChairs(true)));
    AssetId first;
    {
        BakePass pass(scene);
        REQUIRE(pass.ready);
        REQUIRE(pass.Finish(HlodStandInOutcome::Baked));
        const HlodStandInPlan& plan = pass.bake->Plan();
        CHECK((plan.data.actors.Size() == 2 && plan.data.cells.Size() == 2));
        first = plan.data.hlodLevel;
        CHECK(pass.service.Index().FindById(first));
    }

    // 확정은 레벨을 잇고, 다시 구우면 모두 이어 쓴다. 앞 HLOD 레벨은 지워진다.
    BakePass pass(scene);
    REQUIRE(pass.ready);
    REQUIRE(pass.Finish(HlodStandInOutcome::Reused));
    CHECK(pass.bake->Target().isLinked);
    const AssetId second = pass.bake->Plan().data.hlodLevel;
    CHECK(!(second == first));
    CHECK(pass.service.Index().FindById(second));
    CHECK(!pass.service.Index().FindById(first));
}

// 확인은 아무것도 쓰지 않고, 굽기 전에는 다르다고, 구운 뒤에는 같다고 답한다.
TEST(HlodLevelBake_ChecksWithoutWriting) {
    BakeScene scene("hlod-level-bake-check");
    REQUIRE((scene.ready && scene.SaveLevelWithChairs(true)));
    const auto check = [&](HlodStandInOutcome expected) noexcept {
        BakePass pass(scene);
        auto refusal = pass.ready ? pass.bake->Collect()
                                  : Result<HlodBakeRefusal>::Failure(ErrorCode::InvalidArgument);
        REQUIRE((refusal && refusal.Value() == HlodBakeRefusal::None));
        refusal = pass.bake->OpenCheck();
        REQUIRE((refusal && refusal.Value() == HlodBakeRefusal::None));
        for (uint32 index = 0; index < pass.bake->Run().Count(); ++index) {
            HlodStandInFailure failure(scene.GetAllocator());
            auto outcome = pass.bake->Run().Step(index, failure);
            CHECK((outcome && outcome.Value() == expected));
        }

        CHECK(pass.bake->IsUpToDate() == (expected == HlodStandInOutcome::Reused));
        CHECK(pass.bake->Target().isNewData == (expected == HlodStandInOutcome::Stale));
    };
    check(HlodStandInOutcome::Stale);
    check(HlodStandInOutcome::Stale);
    {
        BakePass pass(scene);
        REQUIRE((pass.ready && pass.Finish(HlodStandInOutcome::Baked)));
    }

    check(HlodStandInOutcome::Reused);
}

TEST(HlodLevelBake_DeletesWhatItPublished) {
    BakeScene scene("hlod-level-bake-delete");
    REQUIRE((scene.ready && scene.SaveLevelWithChairs(true)));
    Allocator& allocator = scene.GetAllocator();
    AssetId published;
    {
        BakePass pass(scene);
        REQUIRE((pass.ready && pass.Finish(HlodStandInOutcome::Baked)));
        published = pass.bake->Plan().data.hlodLevel;
    }

    AssetService service(allocator, scene.scene.project.layout, BakePass::Settings(scene));
    REQUIRE(service.Initialize());
    Array<HlodUndeletedAsset> undeleted(allocator);
    const auto remove = [&]() noexcept {
        return DeleteLevelHlod(allocator, service, scene.scene.lock, FixedId(LevelId),
                               platform::PhysicalFileSystem(), scene.jobs.Root(), undeleted);
    };
    auto deleted = remove();
    REQUIRE((deleted && deleted.Value() && undeleted.IsEmpty()));
    CHECK(!service.Index().FindById(published));

    // 레벨은 빈 자료를 계속 가리킨다.
    HlodPublishTarget target(allocator);
    REQUIRE(ResolveHlodPublishTarget(allocator, service.Packages(), FixedId(LevelId), target));
    CHECK((target.isLinked && !target.isNewData));
    HlodDataValues left(allocator);
    REQUIRE(ReadHlodData(allocator, service.Packages(), target, left));
    CHECK((left.hlodLevel.IsNull() && left.actors.IsEmpty() && left.cells.IsEmpty()));
}

// 셀의 소스를 하나도 읽지 못하면 그 셀은 계획에 없다. 나머지를 다 구워도 게시하지 않는다.
TEST(HlodLevelBake_LostSourcesStopThePublish) {
    BakeScene scene("hlod-level-bake-lost");
    REQUIRE((scene.ready && scene.SaveLevelWithChairs(true, BakeLostMesh)));
    BakePass pass(scene);
    REQUIRE(pass.ready);
    CHECK(!pass.Finish(HlodStandInOutcome::Baked));
    CHECK(pass.bake->Collected().missing.Size() == 1);
    CHECK(pass.bake->Run().Count() == 1);
    CHECK(!pass.bake->Run().IsComplete());
}

// 셀은 있지만 층이 없어 대신이 하나도 없다. 그것도 구운 결과다.
TEST(HlodLevelBake_PublishesWithoutStandIns) {
    BakeScene scene("hlod-level-bake-none");
    REQUIRE((scene.ready && scene.SaveLevelWithChairs(true, ChairMesh, AssetId{})));
    {
        BakePass pass(scene);
        REQUIRE((pass.ready && pass.Finish(HlodStandInOutcome::Baked)));
        CHECK((pass.bake->Run().Count() == 0 && pass.bake->Plan().data.hlodLevel.IsNull()));
        CHECK(pass.bake->Collected().withoutLayer == 2);
    }

    BakePass pass(scene);
    REQUIRE(pass.ready);
    REQUIRE(pass.bake->Collect());
    REQUIRE(pass.bake->OpenCheck());
    CHECK(pass.bake->IsUpToDate());
}

// 고른 셀만 굽는다. 나머지는 기록까지 그대로이고, 낡은 채라는 것이 셀의 행에 남는다.
TEST(HlodLevelBake_BakesOnlyTheChosenCell) {
    BakeScene scene("hlod-level-bake-partial");
    REQUIRE((scene.ready && scene.SaveLevelWithChairs(true)));
    Allocator& allocator = scene.GetAllocator();
    HlodJobChoice choice(allocator);
    HlodDataValues before(allocator);
    uint32 moved = 0;
    {
        BakePass pass(scene);
        REQUIRE((pass.ready && pass.Finish(HlodStandInOutcome::Baked)));
        REQUIRE(ReadHlodData(allocator, pass.service.Packages(), pass.bake->Target(), before));
        REQUIRE(before.actors.Size() == 2);
        moved = before.actors[0].boundsMin.x < before.actors[1].boundsMin.x ? 0 : 1;
        // 먼 셀을 고른다. 고치는 것은 가까운 셀이다.
        REQUIRE(choice.TryAddCell(pass.CellName(1 - moved)));
    }

    {
        BakePass pass(scene);
        REQUIRE((pass.ready && pass.AddChair()));
    }

    {
        BakePass pass(scene);
        REQUIRE(pass.ready);
        REQUIRE(pass.Finish(choice, HlodStandInOutcome::Reused, HlodStandInOutcome::Kept));
        const HlodDataValues& after = pass.bake->Plan().data;
        REQUIRE(after.actors.Size() == 2);
        CHECK(after.actors[moved].key == before.actors[moved].key);
        CHECK(after.actors[moved].boundsMin == before.actors[moved].boundsMin);
    }

    BakePass pass(scene);
    REQUIRE((pass.ready && pass.bake->Collect() && pass.bake->OpenCheck()));
    for (uint32 index = 0; index < pass.bake->Run().Count(); ++index) {
        HlodStandInFailure failure(allocator);
        auto outcome = pass.bake->Run().Step(index, failure);
        REQUIRE(outcome);
        CHECK(outcome.Value() ==
              (index == moved ? HlodStandInOutcome::Stale : HlodStandInOutcome::Reused));
    }

    CHECK(!pass.bake->IsUpToDate());
}

TEST(HlodLevelBake_RefusesAPartWithoutAResult) {
    BakeScene scene("hlod-level-bake-partial-refused");
    REQUIRE((scene.ready && scene.SaveLevelWithChairs(true)));
    HlodJobChoice choice(scene.GetAllocator());
    REQUIRE(choice.TryAddLayer(FixedId(BakeLayer)));
    const auto refuse = [&](HlodPartialProblem expected) noexcept {
        BakePass pass(scene);
        REQUIRE((pass.ready && pass.bake->Collect()));
        auto refusal = pass.bake->Open(scene.scene.lock, choice, false);
        REQUIRE(refusal);
        CHECK(refusal.Value() == HlodBakeRefusal::PartialRefused);
        CHECK(pass.bake->Partial().problem == expected);
    };
    refuse(HlodPartialProblem::NoResult);
    {
        BakePass pass(scene);
        REQUIRE((pass.ready && pass.Finish(HlodStandInOutcome::Baked)));
    }

    REQUIRE(choice.TryAddCell("NoSuchCell"));
    refuse(HlodPartialProblem::NothingChosen);
}

TEST(HlodLevelBake_RefusesWithoutCells) {
    BakeScene scene("hlod-level-bake-plain");
    REQUIRE((scene.ready && scene.SaveLevelWithChairs(false)));
    BakePass pass(scene);
    REQUIRE(pass.ready);
    auto refusal = pass.bake->Collect();
    REQUIRE(refusal);
    CHECK(refusal.Value() == HlodBakeRefusal::NoCells);
}

} // namespace rocks::mesh_batch_test::hlod_level_bake_file
