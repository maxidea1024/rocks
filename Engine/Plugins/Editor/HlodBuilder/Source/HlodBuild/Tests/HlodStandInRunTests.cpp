#include <LevelMeshBatching/Tests/MeshBatchTestScene.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/Tests/AssetDatabaseTestSupport.h>
#include <AssetRuntime/AssetBoundsExtension.h>
#include <Hlod/HlodActor.h>
#include <Hlod/HlodLayerAsset.generated.h>
#include <Hlod/HlodLayerAsset.h>
#include <Hlod/HlodModule.h>
#include <HlodBuild/HlodCollectedSources.h>
#include <HlodBuild/HlodInstancesBuilder.h>
#include <HlodBuild/HlodJobFolder.h>
#include <HlodBuild/HlodLevelDraft.h>
#include <HlodBuild/HlodPublishTarget.h>
#include <HlodBuild/HlodStandInBaker.h>
#include <HlodBuild/HlodStandInPlan.h>
#include <HlodBuild/HlodStandInRun.h>
#include <HlodBuild/StaticMeshSourceConverter.h>
#include <HlodBuildInterface/HlodBuilderTable.h>
#include <HlodBuildInterface/HlodSourceTable.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <TargetProfiles/TargetProfile.h>
#include <TargetProfiles/TargetProfiles.module.generated.h>

// 계획한 대신을 이어 쓰거나 굽는 시험이다(Docs/Design/Hlod 3.5·3.6절).
namespace rocks::mesh_batch_test::hlod_stand_in_run_file {

namespace {

constexpr ContextId RunContext{0x484c4f44ull, 31};
constexpr uint64 RunLayer = 5991;
constexpr uint64 RunMissingMesh = 5992;
constexpr Guid RunPublish{99, 11};
constexpr double RunDistance = 25600.0;

Result<bool> ReadRunBox(Allocator&, ObjectRegistry&, const ObjectAccessContext&, ObjectHandle,
                        Box<double>& box) noexcept {
    box = Box<double>(Vec3d(-10.0, -10.0, -10.0), Vec3d(10.0, 10.0, 10.0));
    return Result<bool>::Success(true);
}

constexpr AssetBoundsHook RunBoundsHook{&ReadRunBox};

struct RunScene : MeshBatchScene {
    explicit RunScene(const char* name) noexcept
        : MeshBatchScene(name), jobs(name), profile(scene.env.allocator),
          builders(scene.env.allocator), converter(GeneratedType<StaticMeshComponent>::Id()),
          sources(scene.env.allocator), target(scene.env.allocator),
          published(scene.env.allocator) {
        AssetTypeHooks hooks;
        hooks.extension = &RunBoundsHook;
        hooks.extensionKind = AssetBoundsExtension;
        auto registered = scene.hooks.Register(GeneratedType<StaticMesh>::Id(), hooks);
        if (registered) {
            bounds = Move(registered.Value());
        }

        ready =
            ready && jobs.made && bounds.IsActive() &&
            RegisterHlodTypes(scene.env.modules).IsOk() &&
            generated::TargetProfiles::RegisterModuleTypes(scene.env.modules).IsOk() &&
            builders.Add(instances).IsOk() && sources.Add(converter).IsOk() &&
            Create("/Game/Hlod/Near", GeneratedType<HlodLayerAsset>::Id(), RunLayer) &&
            Create("/Game/Meshes/Chair", GeneratedType<StaticMesh>::Id(), ChairMesh) &&
            scene.set->Save(FixedId(ChairMesh), scene.lock, EditorSaveOptions{}).IsOk() &&
            scene.set->Save(FixedId(LevelId), scene.lock, EditorSaveOptions{}).IsOk() &&
            ResolveHlodPublishTarget(GetAllocator(), *scene.set, FixedId(LevelId), target).IsOk();
    }

    Allocator& GetAllocator() noexcept {
        return scene.env.allocator;
    }

    bool Create(StringView path, TypeId type, uint64 id) noexcept {
        auto logical = ParseLogicalPath(GetAllocator(), path);
        return logical && scene.set->Create(logical.Value(), type, FixedId(id)).IsOk();
    }

    // 일의 폴더를 두는 디스크의 자리다.
    asset_database_test::TempProject jobs;
    AssetTypeHookRegistration bounds;
    TargetProfile profile;
    HlodInstancesBuilder instances;
    HlodBuilderTable builders;
    StaticMeshSourceConverter converter;
    HlodSourceTable sources;
    HlodPublishTarget target;
    // 앞 굽기가 확정한 것이다.
    HlodDataValues published;
};

// 단계 0의 대신 둘과, 둘을 함께 대신하는 단계 1의 대신 하나를 굽는다.
struct RunPass {
    RunPass(RunScene& owner, uint64 secondMesh = ChairMesh, double secondX = 1000.0,
            bool isChecking = false) noexcept
        : owner(owner), plan(owner.GetAllocator()), collected(owner.GetAllocator()),
          draft(owner.GetAllocator()),
          baker(owner.GetAllocator(), *owner.scene.set, owner.scene.project.files,
                owner.scene.project.index, owner.builders, owner.profile),
          job(owner.GetAllocator(), platform::PhysicalFileSystem()),
          run(owner.GetAllocator(),
              HlodStandInRunInputs{*owner.scene.set, owner.scene.project.index, plan, collected,
                                   owner.published, draft, baker, owner.sources,
                                   isChecking ? nullptr : &job}) {
        ready = AddCell(0, ChairMesh, 0.0) && AddCell(1, secondMesh, secondX) && AddParent();
    }

    bool AddCell(uint32 cell, uint64 mesh, double x) noexcept {
        Allocator& allocator = owner.GetAllocator();
        HlodSource source(allocator);
        source.actor = Guid{99, 100 + cell};
        source.mesh = FixedId(mesh);
        source.canInstance = true;
        source.bounds = Box<double>(Vec3d(x - 10.0, -10.0, -10.0), Vec3d(x + 10.0, 10.0, 10.0));
        Mat4d world = Mat4d::Identity();
        world.m[12] = x;
        HlodCellSources sources(allocator);
        sources.cell = cell;
        sources.layer = FixedId(RunLayer);
        if (!source.component.TryAssign("Mesh") || !source.instances.TryPushBack(world)) {
            return false;
        }

        const Box<double> box = source.bounds;
        HlodPlannedStandIn planned(allocator);
        planned.collected = cell;
        planned.visibleDistance = RunDistance;
        return sources.sources.TryPushBack(Move(source)) &&
               collected.cells.TryPushBack(Move(sources)) &&
               AddRecord(Move(planned), Guid{99, 1 + cell}, 0, box);
    }

    bool AddParent() noexcept {
        HlodPlannedStandIn planned(owner.GetAllocator());
        planned.visibleDistance = RunDistance * 2.0;
        return planned.sources.TryPushBack(0u) && planned.sources.TryPushBack(1u) &&
               AddRecord(Move(planned), Guid{99, 3}, 1,
                         Box<double>(Vec3d(-10.0, -10.0, -10.0), Vec3d(1010.0, 10.0, 10.0)));
    }

    bool AddRecord(HlodPlannedStandIn&& planned, const Guid& cell, uint8 stage,
                   const Box<double>& box) noexcept {
        HlodActorRecord record(owner.GetAllocator());
        record.entity = HlodActorEntityId(FixedId(RunLayer), cell);
        record.sourceCell = cell;
        record.stage = stage;
        record.boundsMin = box.min;
        record.boundsMax = box.max;
        return record.layer.TryAssign(FixedId(RunLayer), StringView()) &&
               plan.data.actors.TryPushBack(Move(record)) &&
               plan.standIns.TryPushBack(Move(planned));
    }

    bool Begin(bool force = false) noexcept {
        EditorLevelWorldDesc desc;
        desc.packages = owner.scene.set.Get();
        desc.types = &owner.scene.env.types;
        desc.names = &owner.scene.env.names;
        desc.name = "HlodRun";
        desc.context = RunContext;
        HlodJobChoice choice(owner.GetAllocator());
        choice.force = force;
        auto started = job.Open(owner.jobs.Root(), owner.published.publishId, choice, false);
        return ready && started && started.Value() != HlodJobStart::Pending && baker.Begin() &&
               draft.Open(desc, owner.published.hlodLevel) && run.Begin();
    }

    HlodStandInOutcome Step(uint32 index, HlodStandInFailure& failure) noexcept {
        auto outcome = run.Step(index, failure);
        CHECK(outcome);
        return outcome ? outcome.Value() : HlodStandInOutcome::Failed;
    }

    // 셋의 결과가 모두 expected인지다.
    bool StepAll(HlodStandInOutcome expected) noexcept {
        bool same = true;
        for (uint32 index = 0; index < run.Count(); ++index) {
            HlodStandInFailure failure(owner.GetAllocator());
            same = Step(index, failure) == expected && same;
        }

        return same && run.IsComplete();
    }

    // 확정한 것으로 친다.
    bool Publish() noexcept {
        auto level = draft.Save(owner.scene.lock, owner.target);
        if (!level || !job.Finish()) {
            return false;
        }

        owner.published = Move(plan.data);
        owner.published.publishId = RunPublish;
        owner.published.hlodLevel = level.Value();
        return true;
    }

    RunScene& owner;
    HlodStandInPlan plan;
    HlodCollectedSources collected;
    HlodLevelDraft draft;
    HlodStandInBaker baker;
    HlodJobFolder job;
    HlodStandInRun run;
    bool ready = false;
};

} // namespace

TEST(HlodStandInRun_ReusesWhatWasPublished) {
    RunScene scene("hlod-run-reuse");
    REQUIRE(scene.ready);
    {
        RunPass pass(scene);
        REQUIRE(pass.Begin());
        CHECK(pass.run.Count() == 3);
        HlodStandInFailure failure(scene.GetAllocator());
        CHECK(!pass.run.Step(1, failure));
        REQUIRE(pass.StepAll(HlodStandInOutcome::Baked));
        CHECK(!(pass.plan.data.actors[2].content == pass.plan.data.actors[0].content));
        REQUIRE(pass.Publish());
    }

    {
        RunPass pass(scene);
        REQUIRE(pass.Begin());
        CHECK(pass.StepAll(HlodStandInOutcome::Reused));
        for (usize index = 0; index < 3; ++index) {
            // 저장했다 연 것의 content도 같아야 위 단계가 다시 구워지지 않는다.
            CHECK(pass.plan.data.actors[index].content == scene.published.actors[index].content);
        }
    }

    RunPass pass(scene);
    REQUIRE(pass.Begin(true));
    CHECK(pass.StepAll(HlodStandInOutcome::Baked));
}

// 바뀐 소스의 대신과 그 위만 다시 굽는다.
TEST(HlodStandInRun_BakesOnlyWhatChanged) {
    RunScene scene("hlod-run-changed");
    REQUIRE(scene.ready);
    {
        RunPass pass(scene);
        REQUIRE((pass.Begin() && pass.StepAll(HlodStandInOutcome::Baked) && pass.Publish()));
    }

    RunPass pass(scene, ChairMesh, 900.0);
    REQUIRE(pass.Begin());
    HlodStandInFailure failure(scene.GetAllocator());
    CHECK(pass.Step(0, failure) == HlodStandInOutcome::Reused);
    CHECK(pass.Step(1, failure) == HlodStandInOutcome::Baked);
    CHECK(pass.Step(2, failure) == HlodStandInOutcome::Baked);
    CHECK(pass.run.IsComplete());
}

// 확인만 할 때는 굽지 않고, 낡은 것과 그 위를 나눠 알린다.
TEST(HlodStandInRun_ChecksWithoutBaking) {
    RunScene scene("hlod-run-check");
    REQUIRE(scene.ready);
    {
        RunPass pass(scene);
        REQUIRE((pass.Begin() && pass.StepAll(HlodStandInOutcome::Baked) && pass.Publish()));
    }

    {
        RunPass pass(scene, ChairMesh, 1000.0, true);
        REQUIRE(pass.Begin());
        CHECK(pass.StepAll(HlodStandInOutcome::Reused));
    }

    RunPass pass(scene, ChairMesh, 900.0, true);
    REQUIRE(pass.Begin());
    HlodStandInFailure failure(scene.GetAllocator());
    CHECK(pass.Step(0, failure) == HlodStandInOutcome::Reused);
    CHECK(pass.Step(1, failure) == HlodStandInOutcome::Stale);
    CHECK(pass.Step(2, failure) == HlodStandInOutcome::MayBeStale);
    CHECK(!pass.run.IsComplete());
}

// 멈춘 굽기의 것을 이어 쓴다.
TEST(HlodStandInRun_ResumesTheJob) {
    RunScene scene("hlod-run-resume");
    REQUIRE(scene.ready);
    {
        RunPass pass(scene);
        REQUIRE(pass.Begin());
        HlodStandInFailure failure(scene.GetAllocator());
        REQUIRE(pass.Step(0, failure) == HlodStandInOutcome::Baked);
        CHECK(!pass.run.IsComplete());
    }

    RunPass pass(scene);
    REQUIRE(pass.Begin());
    HlodStandInFailure failure(scene.GetAllocator());
    CHECK(pass.Step(0, failure) == HlodStandInOutcome::Resumed);
    CHECK(pass.Step(1, failure) == HlodStandInOutcome::Baked);
    CHECK(pass.Step(2, failure) == HlodStandInOutcome::Baked);
    CHECK(pass.run.IsComplete());
}

// 하나가 실패해도 나머지는 굽고, 실패한 것을 소스로 쓰는 위 단계는 시작하지 않는다.
TEST(HlodStandInRun_FailureBlocksTheStageAbove) {
    RunScene scene("hlod-run-failure");
    REQUIRE(scene.ready);
    RunPass pass(scene, RunMissingMesh);
    REQUIRE(pass.Begin());
    HlodStandInFailure failure(scene.GetAllocator());
    CHECK(pass.Step(0, failure) == HlodStandInOutcome::Baked);
    CHECK(pass.Step(1, failure) == HlodStandInOutcome::Failed);
    CHECK((failure.problem == HlodStandInProblem::SourceMissing &&
           failure.asset == FixedId(RunMissingMesh)));
    CHECK(pass.Step(2, failure) == HlodStandInOutcome::Blocked);
    CHECK(!pass.run.IsComplete());
}

} // namespace rocks::mesh_batch_test::hlod_stand_in_run_file
