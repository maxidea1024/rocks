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
        options.navigationData = data;
        options.main = true;
        return Adopt(main_.View(), Move(options), elapsed);
    }

    // data를 가진 셀을 편입하고 걸린 시간을 elapsed에 쓴다.
    ObjectHandle AdoptCell(Span<const uint8> data, int32 cell, uint64& elapsed) noexcept {
        LevelAdoptOptions options;
        options.levelAsset = BenchMap;
        options.navigationData = data;
        options.streamingCell = cell;
        return Adopt(empty_.View(), Move(options), elapsed);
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

// 셀을 모두 올렸다가 모두 내린다. 내린 뒤 tile이 남으면 거짓이다.
bool MeasureCells(Allocator& memory, TypeRegistry& types, NamePool& names,
                  const NavLevelData& whole, double chunkSize) noexcept {
    Array<NavTileChunk> chunks(NavigationAllocator());
    if (!BuildNavTileChunks(whole, chunkSize, chunks)) {
        return false;
    }

    Result<Array<uint8>> main = WriteNavMainData(whole);
    NavigationScene scene(memory, types, names, 2, nullptr);
    uint64 mainTime = 0;
    if (!main || !scene.Ready() || !scene.PrepareLevels() ||
        scene.AdoptMain(main.Value().View(), mainTime).IsNull() || !scene.Get().BeginPlay()) {
        return false;
    }

    const NavMesh& mesh = scene.Navigation().AgentNavMesh(0);
    const uint32 firstPool = mesh.TilePoolSize();
    Spread open;
    Spread copy;
    Spread attach;
    Spread grow;
    Spread frame;
    Spread detach;
    usize mostTiles = 0;
    usize mostBytes = 0;
    Array<ObjectHandle> levels(memory);
    for (usize i = 0; i < chunks.Size(); ++i) {
        const NavTileChunk* const placed[] = {&chunks[i]};
        Result<Array<uint8>> cell = WriteNavCellData(whole, placed);
        if (!cell) {
            return false;
        }

        mostTiles = chunks[i].tiles.Size() > mostTiles ? chunks[i].tiles.Size() : mostTiles;
        mostBytes = cell.Value().Size() > mostBytes ? cell.Value().Size() : mostBytes;
        // 붙이기 안에서 하는 일 가운데 검사와 byte 복사만 따로 잰다.
        if (!MeasureData(cell.Value().View(), open, copy)) {
            return false;
        }

        const uint32 pool = mesh.TilePoolSize();
        uint64 elapsed = 0;
        const ObjectHandle level =
            scene.AdoptCell(cell.Value().View(), static_cast<int32>(i), elapsed);
        if (level.IsNull() || !levels.TryPushBack(level)) {
            return false;
        }

        (mesh.TilePoolSize() == pool ? attach : grow).Add(elapsed);
        const uint64 started = platform::MonotonicNanoseconds();
        if (!scene.Get().Tick(FrameSeconds)) {
            return false;
        }

        frame.Add(platform::MonotonicNanoseconds() - started);
    }

    const uint32 attached = mesh.TileCount();
    // navigation 데이터가 없는 셀의 편입이다.
    Spread bare;
    for (usize i = 0; i < chunks.Size(); ++i) {
        uint64 elapsed = 0;
        uint64 removed = 0;
        const ObjectHandle level =
            scene.AdoptCell({}, static_cast<int32>(chunks.Size() + i), elapsed);
        if (level.IsNull() || !scene.Remove(level, removed)) {
            return false;
        }

        bare.Add(elapsed);
    }

    for (const ObjectHandle level : levels) {
        uint64 elapsed = 0;
        if (!scene.Remove(level, elapsed)) {
            return false;
        }

        detach.Add(elapsed);
    }

    printf("navigation chunk=%.0fm cells=%zu tiles=%u largestCell=%zutiles/%zuKiB main=%.3fms "
           "pool=%u->%u\n",
           chunkSize * 0.01, chunks.Size(), attached, mostTiles, mostBytes / 1024,
           Milliseconds(mainTime), firstPool, mesh.TilePoolSize());
    printf("  attach=%.3f/%.3fms grow(%u)=%.3f/%.3fms nextFrame=%.3f/%.3fms detach=%.3f/%.3fms "
           "withoutData=%.3f/%.3fms (average/longest)\n",
           attach.Average(), Milliseconds(attach.longest), grow.count, grow.Average(),
           Milliseconds(grow.longest), frame.Average(), Milliseconds(frame.longest),
           detach.Average(), Milliseconds(detach.longest), bare.Average(),
           Milliseconds(bare.longest));
    printf("  open=%.3f/%.3fms copy=%.3f/%.3fms (average/longest, part of the attach)\n",
           open.Average(), Milliseconds(open.longest), copy.Average(), Milliseconds(copy.longest));
    return mesh.TileCount() == 0 && scene.Get().Shutdown().IsOk();
}

bool Run(Allocator& memory, TypeRegistry& types, NamePool& names) noexcept {
    const Array<uint8> bytes = BuildWhole(memory, types, names);
    Result<NavLevelData> whole = NavLevelData::Open(bytes.View());
    if (!whole) {
        printf("navigation floor build failed\n");
        return false;
    }

    for (const double chunkSize : ChunkSizes) {
        if (!MeasureCells(memory, types, names, whole.Value(), chunkSize)) {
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
