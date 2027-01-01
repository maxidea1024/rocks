// 볼륨들을 다시 뿌리는 일의 시험이다(Docs/Design/Foliage 13.8절, 13.11절 FL5c): worker의 수와
// 상관없는 답, 취소와 실패, 읽기를 기다림, 포갠 볼륨, 0그루, 지우기, 한도, 되돌리기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Spawn/FoliageSceneRoom.h"
#include "FoliageActorStrokeTestSupport.h"
#include "FoliageFillTestSupport.h"
#include "FoliageSpawnJobTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Function.h>
#include <Platform/Atomics.h>
#include <Platform/Thread.h>
#include <Task/WorkerScheduler.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks::test::foliage_spawn_job_tests_file {

namespace {

using namespace rocks::test::foliage_spawn_job;

// 진행이 뒤로 가지 않는지 보며 한 걸음씩 steps번 간다. 먼저 끝나면 거기서 멈춘다.
FoliageSpawnStage Walk(FoliageSpawnJob& job, usize steps) noexcept {
    FoliageSpawnProgress before = job.Progress();
    for (usize step = 0; step < steps && before.stage != FoliageSpawnStage::Ready; ++step) {
        CHECK(job.Tick(0));
        const FoliageSpawnProgress after = job.Progress();
        CHECK(after.stage >= before.stage && after.done <= after.total);
        CHECK(after.stage != before.stage || after.done >= before.done);
        before = after;
    }

    return before.stage;
}

} // namespace

// worker가 몇이든, 몇 걸음에 나눠 가든 답이 같다. Apply 전에는 레벨이 그대로다.
TEST(FoliageTools_ForestIsTheSameOnAnyNumberOfWorkers) {
    JobBench rig;
    FoliageSpawnJob alone = rig.Begin();
    REQUIRE(RunToEnd(alone) == ErrorCode::None);
    CHECK(rig.bench.CountAll() == 0 && rig.bench.sink.recorded == 0);
    const FoliageSpawnProgress progress = alone.Progress();
    CHECK(progress.planted > 50 && progress.done == progress.total && progress.twins == 0);
    const FoliageStrokeOutcome planted = rig.Apply(alone);
    CHECK(planted.added == progress.planted && planted.removed == 0);
    CHECK(rig.bench.CountAll() == progress.planted && rig.bench.sink.recorded == 1);
    CHECK(rig.CountOf(rig.volume) == progress.planted);

    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 4;
    REQUIRE(scheduler.Start(config));
    {
        FoliageSpawnJob many = rig.Begin(&scheduler);
        REQUIRE(RunToEnd(many) == ErrorCode::None);
        const FoliageSpawnDifference same = rig.Compare(many);
        CHECK(same.IsEmpty() && same.kept == progress.planted);
    }

    FoliageSpawnJob slow = rig.Begin();
    REQUIRE(Walk(slow, 100000) == FoliageSpawnStage::Ready);
    CHECK(rig.Compare(slow).IsEmpty());
    CHECK(rig.Apply(slow).added == 0 && rig.bench.sink.recorded == 1);
    REQUIRE(scheduler.Shutdown());
}

// 어느 걸음에서 그만두어도 레벨은 그대로다. 그 뒤에는 늘 Cancelled다.
TEST(FoliageTools_SpawningCanStopAtAnyStep) {
    JobBench rig;
    bool seen[6] = {};
    usize steps = 0;
    for (bool isFinished = false; !isFinished; ++steps) {
        FoliageSpawnJob job = rig.Begin();
        const FoliageSpawnStage stage = Walk(job, steps);
        seen[static_cast<usize>(stage)] = true;
        isFinished = stage == FoliageSpawnStage::Ready;
        job.Cancel();
        CHECK(job.Tick(0).Error() == ErrorCode::Cancelled);
        CHECK(job.Progress().stage == FoliageSpawnStage::Stopped);
        CHECK(job.Compare(rig.bench.sink).Error() == ErrorCode::NotReady);
        CHECK(job.Apply(rig.bench.sink, rig.bench.search, FoliageSpawnDifference{}).Error() ==
              ErrorCode::NotReady);
    }

    CHECK(seen[0] && seen[1] && seen[2] && seen[3] && seen[4]);
    CHECK(rig.bench.CountAll() == 0 && rig.bench.sink.recorded == 0);

    // 일이 아직 시작하지 않았으면 기다리지 않고 그만둔다. worker 하나를 시험이 쥐고 있다.
    {
        SystemAllocator allocator;
        WorkerScheduler scheduler(allocator);
        WorkerSchedulerConfig config;
        config.workerCount = 1;
        REQUIRE(scheduler.Start(config));
        uint32 isOpen = 0;
        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            allocator, [&isOpen](WorkerTaskContext&) noexcept {
                while (platform::AtomicLoad(&isOpen) == 0) {
                    platform::YieldThread();
                }
            });
        REQUIRE(body);
        auto gate = scheduler.Submit(Move(body.Value()));
        REQUIRE(gate);
        {
            FoliageSpawnJob job = rig.Begin(&scheduler);
            auto stage = job.Tick(1'000'000'000);
            CHECK(stage && stage.Value() == FoliageSpawnStage::Simulating);
            CHECK(scheduler.Stats().inFlight == 2 && job.Progress().done == 0);
            job.Cancel();
            CHECK(job.Tick(0).Error() == ErrorCode::Cancelled);
        }

        platform::AtomicStore(&isOpen, 1u);
        REQUIRE(scheduler.Shutdown());
    }

    // worker가 도는 가운데 없애도 끝나기를 기다린다.
    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 2;
    REQUIRE(scheduler.Start(config));
    for (usize count = 0; count < 8; ++count) {
        FoliageSpawnJob job = rig.Begin(&scheduler);
        for (usize step = 0; step < count; ++step) {
            REQUIRE(job.Tick(0));
        }
    }

    CHECK(scheduler.Stats().inFlight == 0);
    REQUIRE(scheduler.Shutdown());
}

// 에셋을 읽는 동안 기다린다. 읽지 못하면 그 에셋을 알리고 레벨은 그대로다.
TEST(FoliageTools_SpawningWaitsForItsAssets) {
    JobBench rig;
    rig.source.waits = 2;
    FoliageSpawnJob job = rig.Begin();
    for (usize tick = 0; tick < 2; ++tick) {
        auto stage = job.Tick(1'000'000'000);
        CHECK(stage && stage.Value() == FoliageSpawnStage::Preparing);
    }

    // 규칙은 읽혔는데 값이 아직이어도 기다린다.
    rig.source.valuesError = ErrorCode::NotReady;
    auto late = job.Tick(1'000'000'000);
    CHECK(late && late.Value() == FoliageSpawnStage::Preparing);
    rig.source.valuesError = ErrorCode::None;

    CHECK(RunToEnd(job) == ErrorCode::None && job.Problem().IsNull());

    const AssetId forest = asset_test::FixedId(ForestSpawner);
    const auto stops = [&rig](ErrorCode error, const AssetId& problem) noexcept {
        FoliageSpawnJob stopped = rig.Begin();
        return RunToEnd(stopped) == error && stopped.Problem() == problem &&
               stopped.Tick(0).Error() == error;
    };
    rig.source.paintError = ErrorCode::NotFound;
    CHECK(stops(ErrorCode::NotFound, rig.bench.type.asset));
    rig.source.paintError = ErrorCode::None;
    rig.source.valuesError = ErrorCode::InvalidArgument;
    CHECK(stops(ErrorCode::InvalidArgument, rig.bench.type.asset));
    rig.source.valuesError = ErrorCode::None;
    rig.source.spawnerError = ErrorCode::CorruptData;
    CHECK(stops(ErrorCode::CorruptData, forest));
    rig.source.spawnerError = ErrorCode::None;
    rig.source.typeCount = 0;
    CHECK(stops(ErrorCode::InvalidArgument, forest));
    rig.source.typeCount = 1;
    rig.source.hasEmptySlot = true;
    CHECK(stops(ErrorCode::InvalidArgument, forest));
    rig.source.hasEmptySlot = false;
    // 씨앗이 너무 많으면 그 종류를 알린다.
    rig.source.density = 1.0e9f;
    CHECK(stops(ErrorCode::CapacityExceeded, rig.bench.type.asset));
    CHECK(rig.bench.CountAll() == 0 && rig.bench.sink.recorded == 0);
}

// 아직 읽는 중인 메시가 있으면 기다린다. 충돌이 없어 광선이 지나가기 때문이다.
TEST(FoliageTools_SpawningWaitsForTheMeshes) {
    JobBench rig(&FillGrass, &foliage_fill::AddFloors);
    World& world = rig.Current();
    auto added = world.AddComponent<StaticMeshComponent>(rig.bench.surface.AddActor());
    SoftObjectRef<StaticMesh> floor(FoliageAllocator());
    REQUIRE(added && floor.TryAssign(asset_test::FixedId(foliage_fill::PlainFloor), StringView()));
    REQUIRE(world.With<StaticMeshComponent>(
        added.Value(),
        [&floor](StaticMeshComponent& mesh) noexcept { return mesh.SetStaticMesh(floor); }));
    FoliageSpawnJob job = rig.Begin();
    for (usize tick = 0; tick < 3; ++tick) {
        auto stage = job.Tick(1'000'000'000);
        CHECK(stage && stage.Value() == FoliageSpawnStage::WaitingForGround);
    }

    REQUIRE(rig.bench.surface.rig.Settle());
    CHECK(RunToEnd(job) == ErrorCode::None && job.Progress().planted > 50);
}

// 충돌이 있고 겹침을 보는 나무도 다시 뿌리면 그대로다. 옛 나무는 없는 셈 친다.
TEST(FoliageTools_RespawningIgnoresItsOwnTrees) {
    JobBench rig([](FoliageTypeStaticMesh& type) noexcept {
        FillGrass(type);
        type.collisionWithWorld = true;
    });
    REQUIRE(rig.bench.type.TryAssign(asset_test::FixedId(TreeType), StringView()));
    REQUIRE(rig.Current().With<FoliageVolume>(
        rig.volume, [](FoliageVolume& volume) noexcept { volume.allowFoliage = true; }));
    const usize planted = rig.Respawn().added;
    REQUIRE(planted > 50 && rig.bench.surface.rig.Settle() && rig.bench.surface.rig.Tick());
    const Vec3d tree = PlaceOf(rig.Current(), AllKeys(rig.bench)[0]);
    const auto top = rig.bench.surface.Look(tree.x, tree.y);
    CHECK(top && top->position.z > 5.0);
    FoliageSpawnJob again = rig.Begin();
    REQUIRE(RunToEnd(again) == ErrorCode::None);
    const FoliageSpawnDifference same = rig.Compare(again);
    CHECK(same.IsEmpty() && same.kept == planted);
}

// 두 종류의 숲이다. 같은 종류를 두 번 적은 spawner는 한 번 적은 것과 같고, 적은 것마다 알린다.
TEST(FoliageTools_RepeatedTypeGrowsOnce) {
    FoliageLogs logs("FoliageSpawn");
    JobBench rig;
    rig.source.listsOther = true;
    CHECK(rig.Respawn().added > 50);
    CHECK(rig.CountType(GrassType) > 20 && rig.CountType(TreeType) > 20);
    const uint32 before = logs.Warnings();
    rig.source.typeCount = 3;
    FoliageSpawnJob job = rig.Begin();
    REQUIRE(RunToEnd(job) == ErrorCode::None);
    CHECK(rig.Compare(job).IsEmpty() && logs.Warnings() == before + 2);
}

// spawner가 둘이어도 값은 한 프레임에 뜬다. 먼저 읽힌 숲이 옛 값을 쓰지 않는다.
TEST(FoliageTools_ForestsAreReadInOneFrame) {
    JobBench rig;
    const ObjectHandle second =
        AddForestVolume(rig.Current(), Vec3d::Zero(), Vec3d(3000.0, 3000.0, 100.0), OtherSpawner);
    const ObjectHandle both[] = {rig.volume, second};
    const Span<const ObjectHandle> volumes(both);
    rig.source.isOtherLoading = true;
    rig.source.radius = TrunkRadius * 3.0f;
    FoliageSpawnJob job = rig.Begin(volumes);
    auto stage = job.Tick(1'000'000'000);
    REQUIRE(stage && stage.Value() == FoliageSpawnStage::Preparing);
    rig.source.isOtherLoading = false;
    rig.source.radius = TrunkRadius;
    REQUIRE(RunToEnd(job) == ErrorCode::None);
    CHECK(rig.Apply(job).added > 100);
    CHECK(rig.CountType(GrassType) == rig.CountOf(rig.volume));
    CHECK(rig.CountType(TreeType) == rig.CountOf(second) && rig.CountOf(second) > 50);
    CHECK(rig.Respawn(volumes).added == 0);
}

// 시작할 수 없는 볼륨이다.
TEST(FoliageTools_SpawningRefusesUnusableVolumes) {
    JobBench rig;
    World& world = rig.Current();
    const auto refuses = [&](Span<const ObjectHandle> volumes, ErrorCode error) noexcept {
        return FoliageSpawnJob::Begin(world, rig.source, volumes, FoliagePaintSettings{}, nullptr)
                   .Error() == error;
    };
    const ObjectHandle twice[] = {rig.volume, rig.volume};
    CHECK(refuses({}, ErrorCode::InvalidArgument));
    CHECK(refuses(Span<const ObjectHandle>(twice), ErrorCode::InvalidArgument));
    const ObjectHandle bare = SpawnVolumeAt<FoliageVolume>(world, Transform{});
    CHECK(refuses(Span<const ObjectHandle>(&bare, 1), ErrorCode::InvalidArgument));
    const ObjectHandle flat = AddForestVolume(world, Vec3d::Zero(), Vec3d(100.0, 100.0, 0.0));
    CHECK(refuses(Span<const ObjectHandle>(&flat, 1), ErrorCode::InvalidArgument));
    const ObjectHandle actor = rig.bench.surface.AddActor();
    CHECK(!FoliageSpawnJob::Begin(world, rig.source, Span<const ObjectHandle>(&actor, 1),
                                  FoliagePaintSettings{}, nullptr));
    FoliagePaintSettings settings;
    settings.gridSize = 0;
    CHECK(FoliageSpawnJob::Begin(world, rig.source, Span<const ObjectHandle>(&rig.volume, 1),
                                 settings, nullptr)
              .Error() == ErrorCode::InvalidArgument);
}

// 도는 동안 볼륨을 지우면 그만둔다. 옮기거나 고친 것은 시작할 때의 값으로 심는다.
TEST(FoliageTools_SpawningUsesTheVolumeAsItWas) {
    JobBench rig;
    World& world = rig.Current();
    REQUIRE(rig.Respawn().added > 50);
    FoliageSpawnJob job = rig.Begin();
    (void)Walk(job, 3);
    REQUIRE(world.With<FoliageVolume>(
        rig.volume, [](FoliageVolume& volume) noexcept { volume.allowStaticMesh = false; }));
    REQUIRE(RunToEnd(job) == ErrorCode::None);
    CHECK(rig.Compare(job).IsEmpty());

    FoliageSpawnJob lost = rig.Begin();
    (void)Walk(lost, 3);
    REQUIRE(world.DestroyActor(rig.volume));
    CHECK(lost.Tick(0).Error() == ErrorCode::Cancelled);

    // 심는 가운데여도 그렇고, 옛 숲은 남는다.
    const ObjectHandle next = AddForestVolume(world, Vec3d::Zero(), Vec3d(1500.0, 1500.0, 100.0));
    (void)rig.Respawn(Span<const ObjectHandle>(&next, 1));
    const usize standing = rig.bench.CountAll();
    FoliageSpawnJob placing = rig.Begin(Span<const ObjectHandle>(&next, 1));
    while (placing.Progress().stage != FoliageSpawnStage::Placing) {
        REQUIRE(placing.Tick(0));
    }

    REQUIRE(placing.Tick(0) && world.DestroyActor(next));
    CHECK(placing.Tick(0).Error() == ErrorCode::Cancelled && rig.bench.CountAll() == standing);
}

// 도는 동안 땅이 바뀌면 처음부터 다시 내린다.
TEST(FoliageTools_RestartedPlacingSeesTheNewGround) {
    JobBench rig;
    FoliageSpawnJob job = rig.Begin();
    job.RestartPlacing();
    CHECK(job.Progress().stage == FoliageSpawnStage::Preparing);
    while (job.Progress().planted < 20) {
        REQUIRE(job.Tick(0));
    }

    (void)rig.bench.surface.AddPlate(50.0, 0.0, 3000.0);
    REQUIRE(rig.bench.surface.rig.Tick());
    job.RestartPlacing();
    REQUIRE(RunToEnd(job) == ErrorCode::None);
    CHECK(rig.Apply(job).added > 50);
    for (const FoliageInstanceKey& key : AllKeys(rig.bench)) {
        CHECK(IsNear(PlaceOf(rig.Current(), key).z, 50.0));
    }
}

// 땅에 하나도 닿지 않으면 옛것을 지운다. 손으로 칠한 것은 그대로다. 되돌리기 한 번으로 돌아온다.
TEST(FoliageTools_RespawningWithoutGroundRemovesTheForest) {
    JobBench rig;
    REQUIRE(rig.bench.PaintOnce(1000.0, 1000.0) == BrushCount && rig.bench.surface.rig.Settle());
    const usize forest = rig.Respawn().added;
    REQUIRE(forest > 50);
    const Array<FoliageInstance> before = rig.bench.CopyAll();
    REQUIRE(rig.Current().With<FoliageVolume>(
        rig.volume, [](FoliageVolume& volume) noexcept { volume.allowStaticMesh = false; }));
    const FoliageStrokeOutcome outcome = rig.Respawn();
    CHECK(outcome.added == 0 && outcome.removed == forest);
    CHECK(rig.bench.CountAll() == BrushCount && rig.bench.sink.recorded == 3);
    REQUIRE(Replay(rig.Current(), rig.bench.sink.changes, true));
    CHECK(IsSame(rig.bench.CopyAll(), before));
}

// 포갠 두 볼륨은 겹친 곳에 한 번만 심고, 고른 차례와 상관없이 같은 숲이다. 하나만 다시 뿌려도 다른
// 것의 나무와 겹치지 않는다.
TEST(FoliageTools_OverlappingVolumesShareTheForest) {
    JobBench rig;
    const Vec3d half(1500.0, 1500.0, 100.0);
    const ObjectHandle both[] = {AddForestVolume(rig.Current(), Vec3d(-500.0, 0.0, 0.0), half),
                                 AddForestVolume(rig.Current(), Vec3d(500.0, 0.0, 0.0), half)};
    const ObjectHandle turned[] = {both[1], both[0]};
    FoliageSpawnJob job = rig.Begin(Span<const ObjectHandle>(both));
    REQUIRE(RunToEnd(job) == ErrorCode::None);
    const FoliageSpawnProgress progress = job.Progress();
    CHECK(progress.twins > 5 && progress.planted > progress.twins);
    CHECK(rig.Apply(job).added == progress.planted && rig.bench.sink.recorded == 1);
    const usize owned[] = {rig.CountOf(both[0]), rig.CountOf(both[1])};
    CHECK(owned[0] > 0 && owned[1] > 0 && owned[0] + owned[1] == progress.planted);

    const auto staysTheSame = [&rig](Span<const ObjectHandle> volumes) noexcept {
        FoliageSpawnJob again = rig.Begin(volumes);
        return RunToEnd(again) == ErrorCode::None && rig.Compare(again).IsEmpty();
    };
    CHECK(staysTheSame(Span<const ObjectHandle>(turned)));
    CHECK(staysTheSame(Span<const ObjectHandle>(both, 1)));
    CHECK(staysTheSame(Span<const ObjectHandle>(both + 1, 1)));
}

// 볼륨마다 자기의 면 필터를 쓴다.
TEST(FoliageTools_VolumesKeepTheirOwnFilters) {
    JobBench rig;
    const Vec3d half(1000.0, 1000.0, 100.0);
    const ObjectHandle both[] = {AddForestVolume(rig.Current(), Vec3d(-1500.0, 0.0, 0.0), half),
                                 AddForestVolume(rig.Current(), Vec3d(1500.0, 0.0, 0.0), half)};
    REQUIRE(rig.Current().With<FoliageVolume>(
        both[0], [](FoliageVolume& volume) noexcept { volume.allowStaticMesh = false; }));
    CHECK(rig.Respawn(Span<const ObjectHandle>(both)).added > 5);
    CHECK(rig.CountOf(both[0]) == 0 && rig.CountOf(both[1]) > 5);
}

// 지우기는 고른 볼륨의 것만 지우고 한 번 기록한다. 지울 것이 없으면 기록하지 않는다.
TEST(FoliageTools_ClearRemovesOnlyTheVolumes) {
    JobBench rig;
    REQUIRE(rig.bench.PaintOnce(1000.0, 1000.0) == BrushCount && rig.bench.surface.rig.Settle());
    const ObjectHandle other =
        AddForestVolume(rig.Current(), Vec3d(8000.0, 0.0, 0.0), Vec3d(1000.0, 1000.0, 100.0));
    (void)rig.bench.surface.AddPlate(0.0, 8000.0, 1000.0);
    const ObjectHandle both[] = {rig.volume, other};
    REQUIRE(rig.Respawn(Span<const ObjectHandle>(both)).added > 50);
    const usize first = rig.CountOf(rig.volume);
    const usize second = rig.CountOf(other);
    const Span<const ObjectHandle> one(&rig.volume, 1);
    REQUIRE(first > 0 && second > 0);

    rig.bench.sink.canEdit = false;
    auto refused = ClearFoliageVolumes(rig.Current(), rig.bench.sink, rig.bench.search, one);
    CHECK(refused && refused.Value().removed == 0 && refused.Value().refusedByLevel == first);
    rig.bench.sink.canEdit = true;

    auto cleared = ClearFoliageVolumes(rig.Current(), rig.bench.sink, rig.bench.search, one);
    CHECK(cleared && cleared.Value().removed == first && rig.bench.sink.recorded == 3);
    CHECK(rig.CountOf(rig.volume) == 0 && rig.CountOf(other) == second);
    CHECK(rig.bench.CountAll() == BrushCount + second);
    auto again = ClearFoliageVolumes(rig.Current(), rig.bench.sink, rig.bench.search, one);
    CHECK(again && again.Value().removed == 0 && rig.bench.sink.recorded == 3);

    // 볼륨이 아닌 것은 받지 않는다. null을 받으면 주인을 찾을 수 없는 식생이 모두 지워진다.
    REQUIRE(rig.Current().DestroyActor(other) && rig.bench.surface.rig.Tick());
    for (const ObjectHandle wrong : {ObjectHandle{}, rig.plate, other}) {
        CHECK(ClearFoliageVolumes(rig.Current(), rig.bench.sink, rig.bench.search,
                                  Span<const ObjectHandle>(&wrong, 1))
                  .Error() == ErrorCode::InvalidArgument);
    }

    CHECK(rig.bench.CountAll() == BrushCount + second);
}

// 기록하지 못하면 심은 것도 모두 그대로다. 그 뒤에 같은 일로 다시 심을 수 있다.
TEST(FoliageTools_FailedRespawnLeavesTheLevel) {
    JobBench rig;
    FoliageSpawnJob job = rig.Begin();
    REQUIRE(RunToEnd(job) == ErrorCode::None);
    rig.bench.sink.canPrepare = false;
    CHECK(job.Apply(rig.bench.sink, rig.bench.search, rig.Compare(job)).Error() ==
          ErrorCode::OutOfMemory);
    CHECK(rig.bench.CountAll() == 0 && rig.bench.sink.recorded == 0);
    rig.bench.sink.canPrepare = true;
    CHECK(rig.Apply(job).added == job.Progress().planted);

    // 새 칸을 만들지 못하면 옛 숲이 그대로 선다.
    const Array<FoliageInstance> before = rig.bench.CopyAll();
    const int32 recorded = rig.bench.sink.recorded;
    FoliagePaintSettings finer;
    finer.gridSize = FoliageSettings::MinGridSize;
    FoliageSpawnJob other = BeginJob(rig.Current(), rig.source,
                                     Span<const ObjectHandle>(&rig.volume, 1), nullptr, finer);
    REQUIRE(RunToEnd(other) == ErrorCode::None);
    const FoliageSpawnDifference moved = rig.Compare(other);
    REQUIRE(!moved.added.IsEmpty() && !moved.removed.IsEmpty());
    rig.bench.sink.canSpawnCells = false;
    CHECK(other.Apply(rig.bench.sink, rig.bench.search, moved).Error() == ErrorCode::OutOfMemory);
    CHECK(IsSame(rig.bench.CopyAll(), before) && rig.bench.sink.recorded == recorded);
}

// Actor를 놓는 종류는 식물마다 Actor가 생긴다. 다시 뿌려도 그 Actor에 막히지 않는다.
TEST(FoliageTools_ActorTypesSpawnTheirActors) {
    foliage_actor_stroke::ActorBench actors;
    actors.source.collisionWithWorld = true;
    (void)actors.bench.surface.AddPlate(0.0, 5000.0, 2000.0);
    const ObjectHandle volume =
        AddForestVolume(actors.Current(), Vec3d(5000.0, 0.0, 0.0), Vec3d(2000.0, 2000.0, 100.0));
    REQUIRE(actors.Current().With<FoliageVolume>(
        volume, [](FoliageVolume& value) noexcept { value.allowFoliage = true; }));
    const Span<const ObjectHandle> volumes(&volume, 1);
    FakeSpawnSource source;
    source.type = &actors.bench.type;
    source.context = &actors;
    source.makePaint = [](void* context) noexcept {
        return static_cast<foliage_actor_stroke::ActorBench*>(context)->Bush();
    };
    FoliageSpawnJob job = BeginJob(actors.Current(), source, volumes);
    REQUIRE(RunToEnd(job) == ErrorCode::None);
    auto difference = job.Compare(actors.bench.sink);
    REQUIRE(difference);
    auto planted = job.Apply(actors.bench.sink, actors.bench.search, difference.Value());
    REQUIRE(planted && actors.bench.surface.rig.Settle());
    CHECK(planted.Value().added > 20 && actors.CountActors() == planted.Value().added);
    CHECK(actors.IsWhole());

    // 놓은 Actor가 모두 막아도 자기의 것이면 지나간다.
    actors.Current().ForEachActor([&](ObjectHandle actor) noexcept {
        ObjectHandle root;
        (void)actors.Current().With<TriggerBox>(
            actor, [&root](const TriggerBox& box) noexcept { root = box.RootComponent(); });
        (void)actors.Current().With<PrimitiveComponent>(root, [](PrimitiveComponent& box) noexcept {
            CHECK(box.SetCollisionProfileName("BlockAll"));
        });
    });
    REQUIRE(actors.bench.surface.rig.Tick());
    FoliageSpawnJob again = BeginJob(actors.Current(), source, volumes);
    REQUIRE(RunToEnd(again) == ErrorCode::None);
    auto same = again.Compare(actors.bench.sink);
    CHECK(same && same.Value().IsEmpty() && same.Value().kept == planted.Value().added);

    // 놓을 Actor를 만들지 못하면 옛 Actor까지 그대로다.
    const Array<FoliageInstance> before = actors.bench.CopyAll();
    source.radius = TrunkRadius * 2.0f;
    FoliageSpawnJob wider = BeginJob(actors.Current(), source, volumes);
    REQUIRE(RunToEnd(wider) == ErrorCode::None);
    auto changed = wider.Compare(actors.bench.sink);
    REQUIRE(changed && !changed.Value().added.IsEmpty() && !changed.Value().removed.IsEmpty());
    actors.bench.sink.canSpawnActors = false;
    CHECK(wider.Apply(actors.bench.sink, actors.bench.search, changed.Value()).Error() ==
          ErrorCode::OutOfMemory);
    actors.bench.sink.canSpawnActors = true;
    REQUIRE(actors.bench.surface.rig.Tick());
    CHECK(IsSame(actors.bench.CopyAll(), before) && actors.IsWhole());

    CHECK(ClearFoliageVolumes(actors.Current(), actors.bench.sink, actors.bench.search, volumes) &&
          actors.bench.surface.rig.Tick() && actors.CountActors() == 0);
}

// 장면의 한도까지는 심고 넘으면 막는다. 줄어드는 것은 막지 않는다.
TEST(FoliageTools_SpawningMindsTheSceneLimit) {
    JobBench rig;
    REQUIRE(rig.bench.PaintOnce(1000.0, 1000.0) == BrushCount && rig.bench.surface.rig.Settle());
    FoliageSpawnJob job = rig.Begin();
    REQUIRE(RunToEnd(job) == ErrorCode::None);
    const usize planted = job.Progress().planted;
    CHECK(job.Compare(rig.bench.sink, BrushCount + planted - 1).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(job.Compare(rig.bench.sink, BrushCount + planted));
    CHECK(rig.Apply(job).added == planted);
    // 이미 심은 것은 새로 세지 않는다.
    FoliageSpawnJob again = rig.Begin();
    REQUIRE(RunToEnd(again) == ErrorCode::None);
    CHECK(again.Compare(rig.bench.sink, 1));
    CHECK(HasFoliageSceneRoom(90, 0, 10, 100) && !HasFoliageSceneRoom(90, 0, 11, 100));
    CHECK(HasFoliageSceneRoom(100, 30, 30, 100) && !HasFoliageSceneRoom(100, 30, 31, 100));
    CHECK(HasFoliageSceneRoom(200, 30, 30, 100) && HasFoliageSceneRoom(200, 30, 0, 100));
}

} // namespace rocks::test::foliage_spawn_job_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
