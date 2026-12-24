#include "NavigationBench.h"

#include "BenchAllocator.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Navigation/NavLevelData.h>
#include <Navigation/NavLevelDataSplit.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavTileChunk.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationSettings.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Object/ModuleTypeRegistrations.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <Task/WorkerScheduler.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <stdio.h>

namespace streaming_bench {

namespace {

using namespace rocks;

constexpr double FrameSeconds = 1.0 / 60.0;
// 바닥 반 크기(cm)다. 기본 묶음(1,024 m) 넷이 든다.
constexpr double FloorHalf = 102400.0;
constexpr double FloorHalfHeight = 10.0;
// 장애물 간격과 반 크기(cm)다. tile마다 다각형이 여럿 생기게 한다.
constexpr double ObstacleSpacing = 2000.0;
constexpr double ObstacleHalf = 300.0;
constexpr double BoundsHalfHeight = 500.0;
// NavMeshBoundsVolume의 기본 반 크기(cm)다.
constexpr double VolumeHalf = 100.0;
// 256 m, 512 m, 그리고 기본값인 1,024 m다.
constexpr double ChunkSizes[] = {25600.0, 51200.0, 102400.0};
// 셀 하나의 tile을 다 붙이거나 뗄 때까지 도는 Tick 수의 위 한계다. 넘으면 멈춘 것으로 본다.
constexpr uint32 MostTicksPerCell = 10000;
constexpr AssetId BenchMap{Guid{0x4e415642454e4348ull, 1}};

double Milliseconds(uint64 nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) * 1.0e-6;
}

// 잰 값들의 평균과 최댓값이다.
struct Spread {
    void Add(uint64 nanoseconds) noexcept {
        total += nanoseconds;
        longest = nanoseconds > longest ? nanoseconds : longest;
        ++count;
    }

    double Average() const noexcept {
        return count == 0 ? 0.0 : Milliseconds(total) / static_cast<double>(count);
    }

    uint64 total = 0;
    uint64 longest = 0;
    uint32 count = 0;
};

// navigation을 켠 게임 World다.
class NavigationScene {
public:
    NavigationScene(Allocator& memory, TypeRegistry& types, NamePool& names, uint64 salt,
                    WorkerScheduler* scheduler) noexcept
        : memory_(memory), types_(types), empty_(memory), main_(memory) {
        subsystems_[0] = NavigationWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "NavigationBench";
        desc.context = {0x4e41564245ull, salt};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.gcScheduler = scheduler;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems_);
        desc.objects.names = &names;
        auto created = UniquePtr<World>::TryMake(memory, memory, types, desc);
        if (!created) {
            ready_ = Result<void>::Failure(created.Error());
            return;
        }

        ready_ = created.Value()->Initialize();
        if (ready_) {
            world_ = Move(created.Value());
        }
    }

    // World를 만들고 초기화한 결과다. 성공이어야 다른 함수를 부를 수 있다.
    const Result<void>& Ready() const noexcept {
        return ready_;
    }

    World& Get() noexcept {
        return *world_;
    }

    NavigationWorldSubsystem& Navigation() noexcept {
        return *world_->GetSubsystem<NavigationWorldSubsystem>();
    }

    Result<void> AddBox(const Vec3d& location, const Vec3d& half) noexcept {
        auto actor = world_->SpawnActor<Actor>();
        if (!actor) {
            return Result<void>::Failure(actor.Error());
        }

        auto box = world_->AddComponentDeferred<BoxComponent>(actor.Value());
        if (!box) {
            return Result<void>::Failure(box.Error());
        }

        auto placed = world_->With<BoxComponent>(
            box.Value(), [&](BoxComponent& value) noexcept -> Result<void> {
                if (auto moved = value.SetRelativeLocation(location); !moved) {
                    return moved;
                }

                return value.SetBoxExtent(half);
            });
        if (!placed) {
            return placed;
        }

        return world_->FinishAddingComponent(box.Value());
    }

    // 주 Level과 셀로 되풀이해 읽을 Level을 저장해 둔다. 원본은 지운다.
    bool PrepareLevels() noexcept {
        auto cell = world_->CreateLevel("Cell");
        if (!cell || !Save(cell.Value(), empty_)) {
            return false;
        }

        auto main = world_->CreateLevel("Main");
        if (!main) {
            return false;
        }

        SpawnParams params;
        params.level = main.Value();
        auto settings = world_->SpawnActor<WorldSettings>(params);
        return settings &&
               world_
                   ->With<WorldSettings>(
                       settings.Value(),
                       [](WorldSettings& value) noexcept { value.streaming.enabled = true; })
                   .IsOk() &&
               Save(main.Value(), main_);
    }

    // data를 가진 주 Level을 편입하고 걸린 시간을 elapsed에 쓴다.
    ObjectHandle AdoptMain(Span<const uint8> data, uint64& elapsed) noexcept {
        LevelAdoptOptions options;
        options.levelAsset = BenchMap;
        options.navigationData = LevelNavigationData::Borrow(data);
        options.main = true;
        return Adopt(main_.View(), Move(options), elapsed);
    }

    // data를 가진 셀을 편입하고 걸린 시간을 elapsed에 쓴다. tile은 뒤의 Tick들이 붙인다.
    ObjectHandle AdoptCell(LevelNavigationData&& data, int32 cell, uint64& elapsed) noexcept {
        LevelAdoptOptions options;
        options.levelAsset = BenchMap;
        options.navigationData = Move(data);
        options.streamingCell = cell;
        return Adopt(empty_.View(), Move(options), elapsed);
    }

    // Tick을 한 번 돌리고 걸린 시간을 elapsed에 쓴다.
    bool Tick(uint64& elapsed) noexcept {
        const uint64 started = platform::MonotonicNanoseconds();
        const bool ticked = world_->Tick(FrameSeconds).IsOk();
        elapsed = platform::MonotonicNanoseconds() - started;
        return ticked;
    }

    // level을 내리고 걸린 시간을 elapsed에 쓴다.
    bool Remove(ObjectHandle level, uint64& elapsed) noexcept {
        const uint64 started = platform::MonotonicNanoseconds();
        const bool removed = world_->DestroyLevel(level).IsOk() && world_->Settle().IsOk();
        elapsed = platform::MonotonicNanoseconds() - started;
        return removed;
    }

private:
    bool Save(ObjectHandle level, Array<uint8>& out) noexcept {
        auto bytes = SaveObjectGraph(memory_, world_->Objects(), world_->Access(), level);
        if (!bytes || !world_->DestroyLevel(level) || !world_->Settle()) {
            return false;
        }

        out = Move(bytes.Value());
        return true;
    }

    // 읽기는 재지 않는다. 편입만 잰다.
    ObjectHandle Adopt(Span<const uint8> graph, LevelAdoptOptions&& options,
                       uint64& elapsed) noexcept {
        auto permit = world_->BeginExternalCreation();
        if (!permit) {
            return {};
        }

        ObjectGraphLoadOptions load;
        load.worldOnlyCreationKey = permit.Value().CreationKey();
        auto root =
            LoadObjectGraph(memory_, world_->Objects(), types_, world_->Access(), graph, load);
        if (!root) {
            return {};
        }

        const uint64 started = platform::MonotonicNanoseconds();
        auto adopted = world_->AdoptLevel(Move(root.Value()), Move(options));
        elapsed = platform::MonotonicNanoseconds() - started;
        return adopted ? adopted.Value().level : ObjectHandle{};
    }

    Allocator& memory_;
    TypeRegistry& types_;
    Array<uint8> empty_;
    Array<uint8> main_;
    WorldSubsystemType subsystems_[1];
    Result<void> ready_ = Result<void>::Success();
    UniquePtr<World> world_;
};

// 바닥을 짓다가 실패한 단계를 알리고 빈 데이터를 돌려준다.
Array<uint8> FloorFailed(const char* step, ErrorCode error) noexcept {
    printf("navigation floor failed: %s (%s)\n", step, ErrorCodeName(error));
    return Array<uint8>(NavigationAllocator());
}

// 바닥 전체의 레벨 navigation 데이터를 짓는다. 실패하면 비어 있다.
Array<uint8> BuildWhole(Allocator& memory, TypeRegistry& types, NamePool& names) noexcept {
    WorkerScheduler scheduler(memory);
    const uint32 processors = platform::LogicalProcessorCount();
    WorkerSchedulerConfig config;
    config.workerCount = processors > 1 ? processors - 1 : 1;
    if (auto started = scheduler.Start(config); !started) {
        return FloorFailed("worker start", started.Error());
    }

    NavigationScene scene(memory, types, names, 1, &scheduler);
    if (!scene.Ready()) {
        return FloorFailed("world", scene.Ready().Error());
    }

    if (auto added = scene.AddBox(Vec3d(0.0, 0.0, -FloorHalfHeight),
                                  Vec3d(FloorHalf, FloorHalf, FloorHalfHeight));
        !added) {
        return FloorFailed("floor", added.Error());
    }

    for (double y = -FloorHalf + ObstacleHalf; y < FloorHalf; y += ObstacleSpacing) {
        for (double x = -FloorHalf + ObstacleHalf; x < FloorHalf; x += ObstacleSpacing) {
            auto added = scene.AddBox(Vec3d(x, y, ObstacleHalf),
                                      Vec3d(ObstacleHalf, ObstacleHalf, ObstacleHalf));
            if (!added) {
                return FloorFailed("obstacles", added.Error());
            }
        }
    }

    const Vec3d scale(FloorHalf / VolumeHalf, FloorHalf / VolumeHalf,
                      BoundsHalfHeight / VolumeHalf);
    auto volume = scene.Get().SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), scale), {}));
    if (!volume) {
        return FloorFailed("bounds volume", volume.Error());
    }

    const uint64 started = platform::MonotonicNanoseconds();
    if (auto began = scene.Get().BeginPlay(); !began) {
        return FloorFailed("begin play", began.Error());
    }

    const NavMesh& mesh = scene.Navigation().AgentNavMesh(0);
    printf("navigation floor tiles=%u build=%.1fms\n", mesh.TileCount(),
           Milliseconds(platform::MonotonicNanoseconds() - started));
    const Box<double> boxes[] = {Box<double>(Vec3d(-FloorHalf, -FloorHalf, -BoundsHalfHeight),
                                             Vec3d(FloorHalf, FloorHalf, BoundsHalfHeight))};
    NavLevelDataWriter writer;
    if (auto added = writer.AddAgent(mesh, {}, boxes, &names); !added) {
        return FloorFailed("level data agent", added.Error());
    }

    Result<Array<uint8>> bytes = writer.Finish();
    if (!bytes) {
        return FloorFailed("level data", bytes.Error());
    }

    if (auto stopped = scene.Get().Shutdown(); !stopped) {
        return FloorFailed("shutdown", stopped.Error());
    }

    return Move(bytes.Value());
}

// 셀 데이터를 여는 시간(검사)과 새 버퍼에 복사하는 시간을 더한다.
bool MeasureData(Span<const uint8> data, Spread& open, Spread& copy) noexcept {
    uint64 started = platform::MonotonicNanoseconds();
    const Result<NavLevelData> opened = NavLevelData::Open(data);
    open.Add(platform::MonotonicNanoseconds() - started);
    if (!opened) {
        return false;
    }

    started = platform::MonotonicNanoseconds();
    Array<uint8> owned(NavigationAllocator());
    const bool copied = owned.TryAppend(data).IsOk();
    copy.Add(platform::MonotonicNanoseconds() - started);
    return copied;
}

// 셀을 올리고 내리며 잰 시간들이다.
struct CellTimes {
    // 셀 데이터를 여는 시간과 복사하는 시간이다. 붙이기에 들지 않는 비교 값이다.
    Spread open;
    Spread copy;
    // 편입 한 번이다. tile을 붙이지 않는다.
    Spread adopt;
    // 편입하고 곧바로 tile을 모두 붙이는 시간이다(막고 기다리기).
    Spread atOnce;
    // tile을 나눠 붙이는 Tick 하나다. 자리를 키운 Tick은 grow에 든다.
    Spread attachTick;
    Spread grow;
    // Level 하나를 파괴하고 정리하는 시간과, 그 뒤 tile을 나눠 떼는 Tick 하나다.
    Spread remove;
    Spread detachTick;
    // 할 일이 없는 Tick과 navigation 데이터가 없는 셀의 편입이다.
    Spread idleTick;
    Spread bare;
};

// 셀의 tile이 다 붙을 때까지 Tick을 돌린다.
bool TickUntilAttached(NavigationScene& scene, const NavMesh& mesh, CellTimes& times) noexcept {
    for (uint32 tick = 0; scene.Navigation().HasPendingLevelTiles(); ++tick) {
        const uint32 pool = mesh.TilePoolSize();
        uint64 elapsed = 0;
        if (tick == MostTicksPerCell || !scene.Tick(elapsed)) {
            return false;
        }

        (mesh.TilePoolSize() == pool ? times.attachTick : times.grow).Add(elapsed);
    }

    return true;
}

// level을 내리고 tile이 remaining개만 남을 때까지 Tick을 돌린다.
bool RemoveCell(NavigationScene& scene, const NavMesh& mesh, ObjectHandle level, usize remaining,
                CellTimes& times) noexcept {
    uint64 elapsed = 0;
    if (!scene.Remove(level, elapsed)) {
        return false;
    }

    times.remove.Add(elapsed);
    for (uint32 tick = 0; mesh.TileCount() > remaining; ++tick) {
        if (tick == MostTicksPerCell || !scene.Tick(elapsed)) {
            return false;
        }

        times.detachTick.Add(elapsed);
    }

    return mesh.TileCount() == remaining;
}

// 할 일이 없는 Tick과 데이터 없는 셀의 편입을 count번 잰다.
bool MeasureEmptyCells(NavigationScene& scene, usize firstCell, usize count,
                       CellTimes& times) noexcept {
    for (usize i = 0; i < count; ++i) {
        uint64 elapsed = 0;
        const ObjectHandle level =
            scene.AdoptCell(LevelNavigationData(), static_cast<int32>(firstCell + i), elapsed);
        times.bare.Add(elapsed);
        if (level.IsNull() || !scene.Tick(elapsed)) {
            return false;
        }

        times.idleTick.Add(elapsed);
        if (!scene.Remove(level, elapsed)) {
            return false;
        }
    }

    return true;
}

// 셀을 모두 올렸다가 모두 내린다. atOnce면 셀마다 막고 기다리기처럼 tile을 한 번에 붙인다.
// 내린 뒤 tile이 남으면 거짓이다.
bool MeasureCells(Allocator& memory, TypeRegistry& types, NamePool& names,
                  const NavLevelData& whole, Span<const NavTileChunk> chunks, bool atOnce,
                  CellTimes& times) noexcept {
    Result<Array<uint8>> main = WriteNavMainData(whole);
    NavigationScene scene(memory, types, names, 2, nullptr);
    uint64 mainTime = 0;
    if (!main || !scene.Ready() || !scene.PrepareLevels() ||
        scene.AdoptMain(main.Value().View(), mainTime).IsNull() || !scene.Get().BeginPlay()) {
        return false;
    }

    const NavMesh& mesh = scene.Navigation().AgentNavMesh(0);
    const uint32 firstPool = mesh.TilePoolSize();
    usize mostTiles = 0;
    usize mostBytes = 0;
    Array<ObjectHandle> levels(memory);
    for (usize i = 0; i < chunks.Size(); ++i) {
        const NavTileChunk* const placed[] = {&chunks[i]};
        Result<Array<uint8>> cell = WriteNavCellData(whole, placed);
        if (!cell || !MeasureData(cell.Value().View(), times.open, times.copy)) {
            return false;
        }

        mostTiles = chunks[i].tiles.Size() > mostTiles ? chunks[i].tiles.Size() : mostTiles;
        mostBytes = cell.Value().Size() > mostBytes ? cell.Value().Size() : mostBytes;
        uint64 elapsed = 0;
        const ObjectHandle level = scene.AdoptCell(LevelNavigationData::Own(Move(cell.Value())),
                                                   static_cast<int32>(i), elapsed);
        if (level.IsNull() || !levels.TryPushBack(level)) {
            return false;
        }

        if (atOnce) {
            const uint64 started = platform::MonotonicNanoseconds();
            scene.Navigation().OnStreamingBlocked();
            times.atOnce.Add(elapsed + (platform::MonotonicNanoseconds() - started));
        } else {
            times.adopt.Add(elapsed);
        }

        if (!TickUntilAttached(scene, mesh, times)) {
            return false;
        }
    }

    const uint32 attached = mesh.TileCount();
    if (!MeasureEmptyCells(scene, chunks.Size(), chunks.Size(), times)) {
        return false;
    }

    usize remaining = attached;
    for (usize i = 0; i < levels.Size(); ++i) {
        remaining -= chunks[i].tiles.Size();
        if (!RemoveCell(scene, mesh, levels[i], remaining, times)) {
            return false;
        }
    }

    printf("  %s: cells=%zu tiles=%u largestCell=%zutiles/%zuKiB main=%.3fms pool=%u->%u\n",
           atOnce ? "at once" : "per tick", chunks.Size(), attached, mostTiles, mostBytes / 1024,
           Milliseconds(mainTime), firstPool, mesh.TilePoolSize());
    return mesh.TileCount() == 0 && scene.Get().Shutdown().IsOk();
}

void PrintSpread(const char* name, const Spread& spread) noexcept {
    printf("    %-11s %.3f/%.3fms x%u\n", name, spread.Average(), Milliseconds(spread.longest),
           spread.count);
}

// 묶음 크기 하나를 나눠 붙이기와 한 번에 붙이기로 잰다.
bool MeasureChunkSize(Allocator& memory, TypeRegistry& types, NamePool& names,
                      const NavLevelData& whole, double chunkSize) noexcept {
    Array<NavTileChunk> chunks(NavigationAllocator());
    if (!BuildNavTileChunks(whole, chunkSize, chunks)) {
        return false;
    }

    printf("navigation chunk=%.0fm tilesPerTick=%d (average/longest)\n", chunkSize * 0.01,
           NavDefaultMaxStreamedTilesPerTick);
    CellTimes times;
    for (const bool atOnce : {false, true}) {
        if (!MeasureCells(memory, types, names, whole, chunks.View(), atOnce, times)) {
            return false;
        }
    }

    PrintSpread("adopt", times.adopt);
    PrintSpread("attachTick", times.attachTick);
    PrintSpread("growTick", times.grow);
    PrintSpread("atOnce", times.atOnce);
    PrintSpread("remove", times.remove);
    PrintSpread("detachTick", times.detachTick);
    PrintSpread("idleTick", times.idleTick);
    PrintSpread("withoutData", times.bare);
    PrintSpread("open", times.open);
    PrintSpread("copy", times.copy);
    return true;
}

bool Run(Allocator& memory, TypeRegistry& types, NamePool& names) noexcept {
    const Array<uint8> bytes = BuildWhole(memory, types, names);
    Result<NavLevelData> whole = NavLevelData::Open(bytes.View());
    if (!whole) {
        printf("navigation floor build failed\n");
        return false;
    }

    for (const double chunkSize : ChunkSizes) {
        if (!MeasureChunkSize(memory, types, names, whole.Value(), chunkSize)) {
            printf("navigation cells failed: chunk %.0f m\n", chunkSize * 0.01);
            return false;
        }
    }

    return true;
}

} // namespace

bool MeasureNavigation(ModuleLoader& modules) noexcept {
    BenchAllocator memory;
    bool measured = false;
    {
        const ModuleLoadReport loaded = modules.Load("Navigation");
        if (!loaded.IsOk()) {
            printf("navigation module load failed: %s\n", loaded.message);
            return false;
        }

        TypeRegistry types(memory);
        ModuleTypeRegistrations registrations(types, memory);
        const ModuleLoadReport attached = modules.AttachTypeRegistrar(registrations);
        if (!attached.IsOk()) {
            printf("navigation type registration failed: %s\n", attached.message);
            return false;
        }

        {
            NamePool names(memory);
            measured = names.Initialize().IsOk() && Run(memory, types, names);
            measured = names.Shutdown().IsOk() && measured;
        }

        modules.DetachTypeRegistrar(registrations);
    }

    if (memory.Live() != 0) {
        printf("navigation leaked %llu allocations\n",
               static_cast<unsigned long long>(memory.Live()));
        return false;
    }

    return measured;
}

} // namespace streaming_bench
