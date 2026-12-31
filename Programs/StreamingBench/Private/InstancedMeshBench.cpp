#include "InstancedMeshBench.h"

#include "BenchAllocator.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Navigation/NavInstancedSurface.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavigationAllocator.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Object/ModuleTypeRegistrations.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <Task/WorkerScheduler.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshLoadInfo.h>
#include <stdio.h>

namespace streaming_bench {

namespace {

using namespace rocks;

constexpr double FrameSeconds = 1.0 / 60.0;
// 바닥 반 크기(cm)다. 512 m 바닥이고 tile이 2,700개쯤이다.
constexpr double FloorHalf = 25600.0;
constexpr double FloorHalfHeight = 10.0;
constexpr double BoundsHalfHeight = 500.0;
// NavMeshBoundsVolume의 기본 반 크기(cm)다.
constexpr double VolumeHalf = 100.0;
// 메시 충돌 상자의 반 크기(cm)다. 기본 agent가 오르지 못하는 높이다.
constexpr double MeshHalf = 50.0;
// 한 변에 놓는 인스턴스 수다. 바닥 전체에 고르게 편다.
constexpr int32 Sides[] = {0, 32, 128, 256};
constexpr uint32 Rounds = 32;
// 바뀐 tile을 모두 지을 때까지 도는 Tick 수의 상한이다.
constexpr uint32 MaxSettleTicks = 16;
constexpr AssetId BenchMesh{Guid{0x4e4156494e535400ull, 1}};

double Milliseconds(uint64 nanoseconds) noexcept {
    return static_cast<double>(nanoseconds) * 1.0e-6;
}

// 되풀이해 잰 값들의 평균과 최댓값이다.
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

// 바닥에 고르게 편 인스턴스 자리다.
bool Spots(int32 side, Array<Transform>& out) noexcept {
    const double spacing = 2.0 * FloorHalf / (side > 0 ? side : 1);
    for (int32 y = 0; y < side; ++y) {
        for (int32 x = 0; x < side; ++x) {
            const Vec3d at(-FloorHalf + (x + 0.5) * spacing, -FloorHalf + (y + 0.5) * spacing, 0.0);
            if (!out.TryPushBack(Transform(Quatd::Identity(), at, Vec3d::One()))) {
                return false;
            }
        }
    }

    return true;
}

// 상자 충돌이 있는 메시의 로드 정보를 채운다.
bool FillMeshInfo(Allocator& memory, TypeRegistry& types, StaticMeshLoadInfo& info) noexcept {
    ObjectRegistry registry(memory, types, {0x4e4156494eull, 1});
    bool filled = false;
    {
        auto made = registry.NewObject<StaticMesh>(registry.OwnerAccess(), TypeIdOf<StaticMesh>());
        if (made) {
            auto borrow =
                registry.ResolveForWrite<StaticMesh>(registry.OwnerAccess(), made.Value().Handle());
            auto mesh =
                borrow ? borrow.Value().Get() : Result<StaticMesh*>::Failure(borrow.Error());
            if (mesh) {
                StaticMesh& value = *mesh.Value();
                value.renderData.box.min = Vec3d(-MeshHalf, -MeshHalf, -MeshHalf);
                value.renderData.box.max = Vec3d(MeshHalf, MeshHalf, MeshHalf);
                value.renderData.sphereRadius = MeshHalf;
                CollisionBox box;
                box.size = Vec3d(MeshHalf, MeshHalf, MeshHalf) * 2.0;
                filled = value.simpleCollision.boxes.TryPushBack(box).IsOk() &&
                         ReadStaticMeshLoadInfo(value, nullptr, info).IsOk();
            }
        }
    }

    return registry.Shutdown(registry.OwnerAccess()).IsOk() && filled;
}

// 바닥과 인스턴스 메시 하나가 있는 편집 World다. 편집 World는 바뀐 tile을 늘 다시 짓는다.
class InstancedScene {
public:
    InstancedScene(Allocator& memory, TypeRegistry& types, NamePool& names, uint64 salt,
                   WorkerScheduler* scheduler) noexcept
        : memory_(memory) {
        subsystems_[0] = NavigationWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "InstancedMeshBench";
        desc.context = {0x4e4156494eull, salt};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        desc.gcScheduler = scheduler;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems_);
        desc.objects.names = &names;
        auto created = UniquePtr<World>::TryMake(memory, memory, types, desc);
        if (created && created.Value()->Initialize()) {
            world_ = Move(created.Value());
        }
    }

    // 바닥, 경계, 인스턴스를 놓는다.
    bool Place(const StaticMeshLoadInfo& mesh, Span<const Transform> spots) noexcept {
        if (!world_ || !AddFloor()) {
            return false;
        }

        const Vec3d scale(FloorHalf / VolumeHalf, FloorHalf / VolumeHalf,
                          BoundsHalfHeight / VolumeHalf);
        if (!world_->SpawnActor<NavMeshBoundsVolume>(
                SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), scale), {}))) {
            return false;
        }

        if (spots.IsEmpty()) {
            return true;
        }

        auto actor = world_->SpawnActor<Actor>();
        if (!actor) {
            return false;
        }

        auto added = world_->AddComponent<InstancedStaticMeshComponent>(actor.Value());
        if (!added) {
            return false;
        }

        component_ = added.Value();
        return Edit([&](InstancedStaticMeshComponent& value) noexcept {
            SoftObjectRef<StaticMesh> reference(memory_);
            return reference.TryAssign(BenchMesh, {}).IsOk() &&
                   value.SetStaticMesh(reference).IsOk() && value.AddInstances(spots).IsOk() &&
                   value.ApplyLoadedMeshInfo(BenchMesh, mesh).IsOk();
        });
    }

    // edit(컴포넌트)의 결과다.
    template <class Fn>
    bool Edit(Fn&& edit) noexcept {
        auto edited = world_->With<InstancedStaticMeshComponent>(
            component_, [&](InstancedStaticMeshComponent& value) noexcept { return edit(value); });
        return edited && edited.Value();
    }

    // Tick 하나를 돌고 걸린 시간을 elapsed에 쓴다.
    bool Tick(uint64& elapsed) noexcept {
        const uint64 started = platform::MonotonicNanoseconds();
        const bool ticked = world_->Tick(FrameSeconds).IsOk();
        elapsed = platform::MonotonicNanoseconds() - started;
        return ticked;
    }

    // 전체 빌드를 하고 걸린 시간을 elapsed에 쓴다.
    bool Build(uint64& elapsed) noexcept {
        const uint64 started = platform::MonotonicNanoseconds();
        const bool built = Navigation().Rebuild().IsOk();
        elapsed = platform::MonotonicNanoseconds() - started;
        return built && Navigation().AgentNavMesh(0).IsValid();
    }

    NavigationWorldSubsystem& Navigation() noexcept {
        return *world_->GetSubsystem<NavigationWorldSubsystem>();
    }

    bool Shutdown() noexcept {
        return world_->Shutdown().IsOk();
    }

private:
    bool AddFloor() noexcept {
        auto actor = world_->SpawnActor<Actor>();
        if (!actor) {
            return false;
        }

        auto box = world_->AddComponentDeferred<BoxComponent>(actor.Value());
        if (!box) {
            return false;
        }

        auto placed = world_->With<BoxComponent>(box.Value(), [](BoxComponent& value) noexcept {
            return value.SetRelativeLocation(Vec3d(0.0, 0.0, -FloorHalfHeight)).IsOk() &&
                   value.SetBoxExtent(Vec3d(FloorHalf, FloorHalf, FloorHalfHeight)).IsOk();
        });
        return placed && placed.Value() && world_->FinishAddingComponent(box.Value()).IsOk();
    }

    Allocator& memory_;
    WorldSubsystemType subsystems_[1];
    UniquePtr<World> world_;
    ObjectHandle component_;
};

// 상자 하나를 spots에 놓은 표면을 되풀이해 만든다. 입력 복사는 재지 않는다.
bool MeasureSurface(Span<const Transform> spots, Spread& out) noexcept {
    // 상자의 꼭짓점 8개와 삼각형 12개다. 번호의 비트가 축마다 부호다.
    constexpr uint32 Triangles[] = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4,
                                    2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
    for (uint32 round = 0; round < Rounds; ++round) {
        Array<Vec3d> vertices(NavigationAllocator());
        Array<uint32> indices(NavigationAllocator());
        Array<Transform> transforms(NavigationAllocator());
        for (uint32 corner = 0; corner < 8; ++corner) {
            if (!vertices.TryPushBack(Vec3d((corner & 1) != 0 ? MeshHalf : -MeshHalf,
                                            (corner & 2) != 0 ? MeshHalf : -MeshHalf,
                                            (corner & 4) != 0 ? MeshHalf : -MeshHalf))) {
                return false;
            }
        }

        if (!indices.TryAppend(Span<const uint32>(Triangles)) || !transforms.TryAppend(spots)) {
            return false;
        }

        const uint64 started = platform::MonotonicNanoseconds();
        auto surface = NavInstancedSurface::Create(Move(vertices), Move(indices), Move(transforms));
        out.Add(platform::MonotonicNanoseconds() - started);
        if (!surface || !surface.Value()) {
            return false;
        }
    }

    return true;
}

// 인스턴스를 하나씩 옮기며 부르는 쪽, 다음 Tick, 할 일이 없는 Tick의 시간을 잰다.
bool MeasureMoves(InstancedScene& scene, Span<const Transform> spots) noexcept {
    Spread edit;
    Spread tick;
    Spread idle;
    const uint64 tilesBefore = scene.Navigation().TileRebuildCount();
    for (uint32 round = 0; round < Rounds; ++round) {
        const usize index = spots.Size() / Rounds * round;
        Transform moved = spots[index];
        moved.translation.x += MeshHalf;
        const uint64 started = platform::MonotonicNanoseconds();
        if (!scene.Edit([&](InstancedStaticMeshComponent& value) noexcept {
                return value
                    .UpdateInstanceTransform(static_cast<int32>(index), moved, false,
                                             TeleportMode::None)
                    .IsOk();
            })) {
            return false;
        }

        edit.Add(platform::MonotonicNanoseconds() - started);
        uint64 elapsed = 0;
        const uint64 rebuilt = scene.Navigation().TileRebuildCount();
        if (!scene.Tick(elapsed)) {
            return false;
        }

        tick.Add(elapsed);
        // 그 Tick이 tile을 짓지 않았으면 잰 값이 다른 것이다.
        if (scene.Navigation().TileRebuildCount() == rebuilt) {
            return false;
        }

        for (uint32 settle = 0; settle < MaxSettleTicks; ++settle) {
            if (!scene.Tick(elapsed)) {
                return false;
            }
        }

        idle.Add(elapsed);
    }

    const uint64 tiles = scene.Navigation().TileRebuildCount() - tilesBefore;
    printf("  move one: edit=%.3f/%.3fms tick=%.3f/%.3fms tiles=%.1f idleTick=%.3f/%.3fms "
           "(average/longest)\n",
           edit.Average(), Milliseconds(edit.longest), tick.Average(), Milliseconds(tick.longest),
           static_cast<double>(tiles) / Rounds, idle.Average(), Milliseconds(idle.longest));
    return true;
}

bool MeasureSide(Allocator& memory, TypeRegistry& types, NamePool& names,
                 const StaticMeshLoadInfo& mesh, int32 side) noexcept {
    Array<Transform> spots(memory);
    if (!Spots(side, spots)) {
        return false;
    }

    Spread surface;
    if (!spots.IsEmpty() && !MeasureSurface(spots.View(), surface)) {
        return false;
    }

    uint64 parallel = 0;
    uint32 workers = 0;
    {
        WorkerScheduler scheduler(memory);
        const uint32 processors = platform::LogicalProcessorCount();
        WorkerSchedulerConfig config;
        workers = processors > 1 ? processors - 1 : 1;
        config.workerCount = workers;
        if (!scheduler.Start(config)) {
            return false;
        }

        InstancedScene scene(memory, types, names, 1, &scheduler);
        if (!scene.Place(mesh, spots.View()) || !scene.Build(parallel) || !scene.Shutdown()) {
            return false;
        }
    }

    // worker가 없으면 tile도 게임 스레드가 짓는다. 옮긴 Tick에 tile 짓기가 모두 든다.
    InstancedScene scene(memory, types, names, 2, nullptr);
    uint64 serial = 0;
    if (!scene.Place(mesh, spots.View()) || !scene.Build(serial)) {
        return false;
    }

    const uint32 tiles = scene.Navigation().AgentNavMesh(0).TileCount();
    printf("instanced mesh instances=%zu tiles=%u surface=%.3f/%.3fms build=%.1fms(one thread) "
           "%.1fms(%u workers) perTile=%.3fms\n",
           spots.Size(), tiles, surface.Average(), Milliseconds(surface.longest),
           Milliseconds(serial), Milliseconds(parallel), workers,
           tiles == 0 ? 0.0 : Milliseconds(serial) / tiles);
    return (spots.IsEmpty() || MeasureMoves(scene, spots.View())) && scene.Shutdown();
}

bool Run(Allocator& memory, TypeRegistry& types, NamePool& names) noexcept {
    StaticMeshLoadInfo mesh(memory);
    if (!FillMeshInfo(memory, types, mesh)) {
        printf("instanced mesh setup failed\n");
        return false;
    }

    for (const int32 side : Sides) {
        if (!MeasureSide(memory, types, names, mesh, side)) {
            printf("instanced mesh failed: %d instances\n", side * side);
            return false;
        }
    }

    return true;
}

} // namespace

bool MeasureInstancedMeshes(ModuleLoader& modules) noexcept {
    BenchAllocator memory;
    bool measured = false;
    {
        constexpr const char* Modules[] = {"Navigation", "WorldIntegration"};
        for (const char* name : Modules) {
            const ModuleLoadReport loaded = modules.Load(name);
            if (!loaded.IsOk()) {
                printf("%s module load failed: %s\n", name, loaded.message);
                return false;
            }
        }

        TypeRegistry types(memory);
        ModuleTypeRegistrations registrations(types, memory);
        const ModuleLoadReport attached = modules.AttachTypeRegistrar(registrations);
        if (!attached.IsOk()) {
            printf("instanced mesh type registration failed: %s\n", attached.message);
            return false;
        }

        {
            NamePool names(memory);
            measured = Run(memory, types, names);
            measured = names.Shutdown().IsOk() && measured;
        }

        modules.DetachTypeRegistrar(registrations);
    }

    if (memory.Live() != 0) {
        printf("instanced mesh leaked %llu allocations\n",
               static_cast<unsigned long long>(memory.Live()));
        return false;
    }

    return measured;
}

} // namespace streaming_bench
