#pragma once

// 볼륨들을 다시 뿌리는 시험의 공용 틀이다(Docs/Design/Foliage 13.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnPlaceTestSupport.h"

#include <Foliage/FoliageSpawner.h>
#include <FoliageTools/Spawn/FoliageSpawnJob.h>
#include <FoliageTools/Spawn/FoliageSpawnSource.h>

namespace rocks::test::foliage_spawn_job {

using namespace rocks::test::foliage_spawn_place;

inline constexpr uint64 ForestSpawner = 0x7f51;

// 종류 하나를 심는 숲의 에셋을 흉내 낸다. 값을 바꾸면 다음 일부터 쓴다.
class FakeSpawnSource final : public FoliageSpawnSource {
public:
    using MakePaint = Optional<FoliagePaintType> (*)(void* context);

    Result<FoliageSpawnPlan>
    ReadSpawner(const SoftObjectRef<FoliageSpawner>& spawner,
                Array<SoftObjectRef<FoliageType>>& types) noexcept override {
        using Out = Result<FoliageSpawnPlan>;
        CHECK(spawner.asset == asset_test::FixedId(ForestSpawner));
        if (IsWaiting()) {
            return Out::Failure(ErrorCode::NotReady);
        }

        if (spawnerError != ErrorCode::None) {
            return Out::Failure(spawnerError);
        }

        for (uint32 index = 0; index < typeCount; ++index) {
            auto copy = type->TryClone(FoliageAllocator());
            if (!copy || !types.TryPushBack(Move(copy.Value()))) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (hasEmptySlot && !types.TryEmplaceBack(FoliageAllocator())) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        return Out::Success(foliage_spawn::MakeSpawnPlan(1000.0));
    }

    Result<FoliageSpawnTypeValues>
    ReadValues(const SoftObjectRef<FoliageType>& wanted) noexcept override {
        FoliageSpawnTypeValues values = foliage_spawn::MakeSpawnType(1, radius);
        values.asset = wanted.asset;
        values.initialSeedDensity = density;
        return Result<FoliageSpawnTypeValues>::Success(Move(values));
    }

    Result<FoliagePaintType> ReadPaint(const SoftObjectRef<FoliageType>&) noexcept override {
        using Out = Result<FoliagePaintType>;
        if (IsWaiting()) {
            return Out::Failure(ErrorCode::NotReady);
        }

        if (paintError != ErrorCode::None) {
            return Out::Failure(paintError);
        }

        auto made = makePaint(context);
        return made ? Out::Success(Move(*made)) : Out::Failure(ErrorCode::OutOfMemory);
    }

    const SoftObjectRef<FoliageType>* type = nullptr;
    MakePaint makePaint = nullptr;
    void* context = nullptr;
    // 앞으로 NotReady로 답할 수다.
    uint32 waits = 0;
    uint32 typeCount = 1;
    bool hasEmptySlot = false;
    float radius = TrunkRadius;
    float density = 4.0f;
    ErrorCode spawnerError = ErrorCode::None;
    ErrorCode paintError = ErrorCode::None;

private:
    bool IsWaiting() noexcept {
        if (waits == 0) {
            return false;
        }

        --waits;
        return true;
    }
};

inline SoftObjectRef<FoliageSpawner> ForestRef() noexcept {
    SoftObjectRef<FoliageSpawner> spawner(FoliageAllocator());
    CHECK(spawner.TryAssign(asset_test::FixedId(ForestSpawner), StringView()));
    return spawner;
}

// center 둘레에 반 크기가 half인 볼륨을 놓고 spawner를 정한다.
inline ObjectHandle AddForestVolume(World& world, const Vec3d& center, const Vec3d& half) noexcept {
    const ObjectHandle volume = SpawnVolumeAt<FoliageVolume>(world, BoxAt(center, half));
    CHECK(world.With<FoliageVolume>(
        volume, [](FoliageVolume& value) noexcept { value.spawner = ForestRef(); }));
    return volume;
}

// 끝까지 돌린다. worker를 기다리는 동안 스레드를 내놓는다.
inline ErrorCode RunToEnd(FoliageSpawnJob& job) noexcept {
    while (true) {
        auto stage = job.Tick(1'000'000'000);
        if (!stage) {
            return stage.Error();
        }

        if (stage.Value() == FoliageSpawnStage::Ready) {
            return ErrorCode::None;
        }

        platform::YieldThread();
    }
}

inline FoliageSpawnJob BeginJob(World& world, FoliageSpawnSource& source,
                                Span<const ObjectHandle> volumes,
                                WorkerScheduler* scheduler = nullptr) noexcept {
    auto job = FoliageSpawnJob::Begin(world, source, volumes, FoliagePaintSettings{}, scheduler);
    if (!job) {
        platform::Fatal("The foliage spawn job did not start");
    }

    return Move(job.Value());
}

// 한 변이 6,000 cm인 판과 그것을 덮는 볼륨이다.
struct JobBench {
    // meshes는 더 쓸 메시다(FoliageFillTestSupport.h의 AddFloors).
    explicit JobBench(
        SurfaceBench::EditGrass edit = &FillGrass,
        SurfaceBench::AddMeshes meshes =
            [](PlantAssets&, Span<MemoryBulkSource>) noexcept { return true; }) noexcept
        : bench(edit, meshes), edit_(edit) {
        plate = bench.surface.AddPlate(0.0, 0.0, 3000.0);
        volume = AddForestVolume(Current(), Vec3d::Zero(), Vec3d(3000.0, 3000.0, 100.0));
        source.type = &bench.type;
        source.context = this;
        source.makePaint = [](void* context) noexcept {
            auto& rig = *static_cast<JobBench*>(context);
            return rig.bench.Capture(rig.edit_);
        };
    }

    World& Current() noexcept {
        return bench.Current();
    }

    FoliageSpawnJob Begin(Span<const ObjectHandle> volumes,
                          WorkerScheduler* scheduler = nullptr) noexcept {
        return BeginJob(Current(), source, volumes, scheduler);
    }

    FoliageSpawnJob Begin(WorkerScheduler* scheduler = nullptr) noexcept {
        return Begin(Span<const ObjectHandle>(&volume, 1), scheduler);
    }

    // 다 돌린 job의 차이다.
    FoliageSpawnDifference Compare(FoliageSpawnJob& job) noexcept {
        auto difference = job.Compare(bench.sink);
        if (!difference) {
            platform::Fatal("The foliage spawn job has no difference");
        }

        return Move(difference.Value());
    }

    // 다 돌린 job을 레벨에 심는다.
    FoliageStrokeOutcome Apply(FoliageSpawnJob& job) noexcept {
        auto applied = job.Apply(bench.sink, bench.search, Compare(job));
        CHECK(applied && bench.surface.rig.Tick());
        return applied ? applied.Value() : FoliageStrokeOutcome{};
    }

    // 다시 뿌린다.
    FoliageStrokeOutcome Respawn(Span<const ObjectHandle> volumes) noexcept {
        FoliageSpawnJob job = Begin(volumes);
        CHECK(RunToEnd(job) == ErrorCode::None);
        return Apply(job);
    }

    FoliageStrokeOutcome Respawn() noexcept {
        return Respawn(Span<const ObjectHandle>(&volume, 1));
    }

    usize CountOf(ObjectHandle owner) noexcept {
        return CountOwned(Current(), AllKeys(bench), Current().GetEntityId(owner));
    }

    StrokeBench bench;
    FakeSpawnSource source;
    ObjectHandle plate;
    ObjectHandle volume;

private:
    SurfaceBench::EditGrass edit_;
};

} // namespace rocks::test::foliage_spawn_job

#endif // ROCKS_WITH_EDITOR_DATA
