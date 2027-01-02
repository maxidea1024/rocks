#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageSpawnForest.h"
#include "FoliageSpawnTwins.h"
#include "FoliageSpawnWork.h"

#include <FoliageTools/Spawn/FoliageSpawnJob.h>
#include <FoliageTools/Spawn/FoliageSpawnPlacer.h>
#include <FoliageTools/Spawn/FoliageSpawnVolume.h>
#include <FoliageTools/Spawn/FoliageSpawnedVolume.h>

namespace rocks {

// 도는 일의 상태다. 걸음(Step)마다 조금씩 나아간다.
struct FoliageSpawnJob::State {
    // 볼륨 하나다.
    struct Area {
        FoliageSpawnVolume volume;
        // forests의 번호다.
        usize forest = 0;
        // 이어 붙이는 일을 냈는지와 끝났는지다.
        bool isLaunched = false;
        bool isJoined = false;
        Array<FoliageSpawnSpot> spots{FoliageAllocator()};
    };

    State(World& owner, FoliageSpawnSource& assets, WorkerScheduler* workers) noexcept
        : world(owner), source(assets), scheduler(workers) {
    }

    // 도는 일이 모두 끝나기를 기다린다.
    ~State() noexcept;
    State(const State&) = delete;
    State& operator=(const State&) = delete;

    Result<void> AddVolume(ObjectHandle volume) noexcept;
    // 볼륨을 다 더한 뒤에 차례를 정한다.
    Result<void> SortAreas() noexcept;

    // 한 걸음 간다. 이번 프레임에 더 할 일이 없으면 거짓이다.
    Result<bool> Step() noexcept;
    // 땅을 기다리는 데로 돌아간다. 심을 자리를 처음부터 다시 찾는다.
    void RestartGround() noexcept;
    // 일을 끝내고 error를 기억한다.
    void Stop(ErrorCode error) noexcept;
    // 지워진 볼륨이 있는지다.
    bool HasLostVolume() const noexcept;

    World& world;
    FoliageSpawnSource& source;
    WorkerScheduler* scheduler;
    FoliagePaintSettings settings;
    CancelSource cancel;
    FoliageSpawnStage stage = FoliageSpawnStage::Preparing;
    ErrorCode error = ErrorCode::None;
    AssetId problem;

    // worker와 placer가 숲의 주소를 쥐므로 하나씩 따로 잡는다.
    Array<UniquePtr<FoliageSpawnForest>> forests{FoliageAllocator()};
    Array<Area> areas{FoliageAllocator()};
    // areas와 같은 차례다.
    Array<FoliageSpawnedVolume> planted{FoliageAllocator()};

private:
    Result<bool> Prepare() noexcept;
    Result<bool> Simulate() noexcept;
    Result<bool> WaitForGround() noexcept;
    // 레벨의 식생을 한 걸음에 한 칸씩 읽는다.
    Result<void> ReadStanding(ObjectHandle cell) noexcept;
    Result<bool> PlaceSome() noexcept;

    // 낼 수 있는 일 하나를 낸다. 없으면 거짓이다.
    Result<bool> LaunchOne() noexcept;
    Result<bool> Launch(FoliageSpawnForest& forest, uint32 variant, usize area) noexcept;
    // 끝난 일 하나의 답을 거둔다. 없으면 거짓이다.
    Result<bool> HarvestOne() noexcept;
    Result<void> Harvest(FoliageSpawnWork& work) noexcept;
    Result<void> OpenArea() noexcept;

    // 낸 차례다.
    Array<UniquePtr<FoliageSpawnWork>> works{FoliageAllocator()};

    // --- 땅이 읽힌 뒤 ---
    Array<ObjectHandle> cells{FoliageAllocator()};
    // 읽은 칸의 수다.
    usize cellsRead = 0;
    Array<ObjectHandle> scratchVolumes{FoliageAllocator()};

    // --- 자리를 찾는 동안 ---
    HashSet<FoliageRowKey> ownRows{FoliageAllocator()};
    FoliageSpawnTwins twins;
    UniquePtr<FoliageSpawnPlacer> placer;
    usize area = 0;
    usize spot = 0;

    // 땅이 읽혀 cells를 읽는 중이다.
    bool isReadingCells = false;

public:
    usize spotsDone = 0;
    usize twinsSkipped = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
