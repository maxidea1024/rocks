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
// other 하나만 심는 숲이다.
inline constexpr uint64 OtherSpawner = 0x7f52;

// 숲의 에셋을 흉내 낸다. ForestSpawner는 type을 typeCount번 적고 listsOther면 other도 적는다. 값을
// 바꾸면 다음 일부터 쓴다.
class FakeSpawnSource final : public FoliageSpawnSource {
public:
    using MakePaint = Optional<FoliagePaintType> (*)(void* context);

    Result<FoliageSpawnPlan>
    ReadSpawner(const SoftObjectRef<FoliageSpawner>& spawner,
                Array<SoftObjectRef<FoliageType>>& types) noexcept override {
        using Out = Result<FoliageSpawnPlan>;
        const bool isOther = spawner.asset == asset_test::FixedId(OtherSpawner);
        CHECK(isOther || spawner.asset == asset_test::FixedId(ForestSpawner));
        if (IsWaiting()) {
            return Out::Failure(ErrorCode::NotReady);
        }

        if (spawnerError != ErrorCode::None) {
            return Out::Failure(spawnerError);
        }

        for (uint32 index = 0; index < typeCount && !isOther; ++index) {
            CHECK(Append(*type, types));
        }

        if (isOther || listsOther) {
            CHECK(Append(*other, types));
        }

        if (hasEmptySlot && !types.TryEmplaceBack(FoliageAllocator())) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        return Out::Success(foliage_spawn::MakeSpawnPlan(1000.0));
    }

    Result<FoliageSpawnTypeValues>
    ReadValues(const SoftObjectRef<FoliageType>& wanted) noexcept override {
        if (valuesError != ErrorCode::None) {
            return Result<FoliageSpawnTypeValues>::Failure(valuesError);
        }

        FoliageSpawnTypeValues values =
            foliage_spawn::MakeSpawnType(IsOther(wanted) ? 2 : 1, radius);
        values.asset = wanted.asset;
        values.initialSeedDensity = density;
        // 시드가 같으면 두 종류가 같은 자리를 뽑아 한쪽이 모두 진다.
        values.distributionSeed = IsOther(wanted) ? 1 : 0;
        return Result<FoliageSpawnTypeValues>::Success(Move(values));
    }

    Result<FoliagePaintType> ReadPaint(const SoftObjectRef<FoliageType>& wanted) noexcept override {
        using Out = Result<FoliagePaintType>;
        if (IsWaiting() || (IsOther(wanted) && isOtherLoading)) {
            return Out::Failure(ErrorCode::NotReady);
        }

        if (paintError != ErrorCode::None) {
            return Out::Failure(paintError);
        }

        auto made = IsOther(wanted) ? makeOther(context) : makePaint(context);
        return made ? Out::Success(Move(*made)) : Out::Failure(ErrorCode::OutOfMemory);
    }

    const SoftObjectRef<FoliageType>* type = nullptr;
    const SoftObjectRef<FoliageType>* other = nullptr;
    MakePaint makePaint = nullptr;
    MakePaint makeOther = nullptr;
    void* context = nullptr;
    // 앞으로 NotReady로 답할 수다.
    uint32 waits = 0;
    uint32 typeCount = 1;
    bool hasEmptySlot = false;
    bool listsOther = false;
    bool isOtherLoading = false;
    float radius = TrunkRadius;
    float density = 4.0f;
    ErrorCode spawnerError = ErrorCode::None;
    ErrorCode paintError = ErrorCode::None;
    ErrorCode valuesError = ErrorCode::None;

private:
    static bool Append(const SoftObjectRef<FoliageType>& from,
                       Array<SoftObjectRef<FoliageType>>& types) noexcept {
        auto copy = from.TryClone(FoliageAllocator());
        return copy && types.TryPushBack(Move(copy.Value()));
    }

    bool IsOther(const SoftObjectRef<FoliageType>& wanted) const noexcept {
        return other != nullptr && wanted.asset == other->asset;
    }

    bool IsWaiting() noexcept {
        if (waits == 0) {
            return false;
        }

        --waits;
        return true;
    }
};

inline SoftObjectRef<FoliageSpawner> ForestRef(uint64 id) noexcept {
    SoftObjectRef<FoliageSpawner> spawner(FoliageAllocator());
    CHECK(spawner.TryAssign(asset_test::FixedId(id), StringView()));
    return spawner;
}

// center 둘레에 반 크기가 half인 볼륨을 놓고 spawner를 정한다.
inline ObjectHandle AddForestVolume(World& world, const Vec3d& center, const Vec3d& half,
                                    uint64 spawner = ForestSpawner) noexcept {
    const ObjectHandle volume = SpawnVolumeAt<FoliageVolume>(world, BoxAt(center, half));
    CHECK(world.With<FoliageVolume>(
        volume, [spawner](FoliageVolume& value) noexcept { value.spawner = ForestRef(spawner); }));
    return volume;
}

// 끝까지 돌린다. worker를 기다리는 동안 스레드를 내놓는다. World를 돌리지 않으므로, 땅이 준비되지
// 않으면 NotReady로 그만둔다.
inline ErrorCode RunToEnd(FoliageSpawnJob& job) noexcept {
    while (true) {
        auto stage = job.Tick(1'000'000'000);
        if (!stage) {
            return stage.Error();
        }

        if (stage.Value() == FoliageSpawnStage::Ready) {
            return ErrorCode::None;
        }

        if (stage.Value() == FoliageSpawnStage::WaitingForGround) {
            return ErrorCode::NotReady;
        }

        platform::YieldThread();
    }
}

inline FoliageSpawnJob BeginJob(World& world, FoliageSpawnSource& source,
                                Span<const ObjectHandle> volumes,
                                WorkerScheduler* scheduler = nullptr,
                                const FoliagePaintSettings& settings = {}) noexcept {
    auto job = FoliageSpawnJob::Begin(world, source, volumes, settings, scheduler);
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
        : bench(edit, meshes), tree(FoliageAllocator()), edit_(edit) {
        plate = bench.surface.AddPlate(0.0, 0.0, 3000.0);
        volume = AddForestVolume(Current(), Vec3d::Zero(), Vec3d(3000.0, 3000.0, 100.0));
        source.type = &bench.type;
        source.context = this;
        source.makePaint = [](void* context) noexcept {
            auto& rig = *static_cast<JobBench*>(context);
            return rig.bench.Capture(rig.edit_);
        };
        // 둘째 종류는 풀의 규칙으로 놓는 나무다.
        CHECK(tree.TryAssign(asset_test::FixedId(TreeType), StringView()));
        AssetRequest request;
        request.id = tree.asset;
        auto ticket = bench.surface.plants.cooked.manager->RequestAsset(request);
        CHECK(ticket && bench.surface.rig.Settle());
        if (ticket) {
            heldTree.Emplace(Move(ticket.Value()));
        }
        source.other = &tree;
        source.makeOther = [](void* context) noexcept {
            auto& rig = *static_cast<JobBench*>(context);
            const AssetId before = rig.bench.type.asset;
            CHECK(rig.bench.type.TryAssign(asset_test::FixedId(TreeType), StringView()));
            auto made = rig.bench.Capture(&FillGrass);
            CHECK(rig.bench.type.TryAssign(before, StringView()));
            return made;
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
        // 심은 식생의 메시를 다 읽어야 다음 일이 땅을 기다리지 않는다.
        CHECK(applied && bench.surface.rig.Settle());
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
        Array<FoliageInstanceKey> keys = KeysOf(FindType(GrassType));
        CHECK(keys.TryAppend(KeysOf(FindType(TreeType)).View()));
        return CountOwned(Current(), keys, Current().GetEntityId(owner));
    }

    // type의 식생의 수다.
    usize CountType(uint64 type) noexcept {
        return FindType(type).Size();
    }

    // type의 식생 모두다.
    Array<FoliageFoundInstance> FindType(uint64 type) noexcept {
        SoftObjectRef<FoliageType> wanted(FoliageAllocator());
        Array<FoliageFoundInstance> found(FoliageAllocator());
        CHECK(wanted.TryAssign(asset_test::FixedId(type), StringView()) &&
              bench.search.Focus(wanted, Vec3d::Zero(), 100000.0) &&
              bench.search.Collect(Vec3d::Zero(), 100000.0, found));
        return found;
    }

    StrokeBench bench;
    SoftObjectRef<FoliageType> tree;
    // 아직 심지 않은 나무의 에셋을 메모리에 붙든다.
    Optional<LoadTicket> heldTree;
    FakeSpawnSource source;
    ObjectHandle plate;
    ObjectHandle volume;

private:
    SurfaceBench::EditGrass edit_;
};

} // namespace rocks::test::foliage_spawn_job

#endif // ROCKS_WITH_EDITOR_DATA
