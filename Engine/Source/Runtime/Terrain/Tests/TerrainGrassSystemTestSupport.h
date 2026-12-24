#pragma once

// grass 수명 시험 공용 틀이다(Docs/Design/Terrain 6.8.7절 3): 손으로 만든 grass map과 종류를 넣은
// 지형, 카메라, 만들어진 grass 읽기.
#include <AssetRuntime/Package.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Config/ConfigContext.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Object/AssetId.h>
#include <Platform/Thread.h>
#include <Task/WorkerScheduler.h>
#include <Terrain/Grass/GrassInstancedStaticMeshComponent.generated.h>
#include <Terrain/Grass/TerrainGrassActor.generated.h>
#include <Terrain/Grass/TerrainGrassType.generated.h>
#include <Terrain/Grass/TerrainGrassType.h>
#include <Terrain/Grass/TerrainGrassTypeTable.h>
#include <Terrain/Grass/TerrainNamedGrassType.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TestSupport/Test.h>

#include "TerrainGrassMapTestSupport.h"
#include "TerrainRenderSendTestSupport.h"

namespace rocks::test::terrain_grass_system {

using terrain_grass_map::GrassKey;
using terrain_grass_map::GrassMapInput;
using terrain_render_send::SendMust;
using terrain_render_send::SendQuads;
using terrain_render_send::SendRig;
using terrain_render_send::SendTerrain;

inline constexpr double GrassScale = 100.0;
// component 한 변의 길이(cm)다.
inline constexpr double GrassSize = SendQuads * GrassScale;
// 700 × 700 cm에 이 밀도면 한 변 14개다: ceil(√(4.9 × 10⁵ × 400 ÷ 10⁶)).
inline constexpr float GrassDensity = 400.0f;
inline constexpr int32 GrassInstances = 14 * 14;
inline constexpr float GrassCull = 1000.0f;
inline constexpr AssetId MeadowId{Guid{0x6772617373747970ull, 1}};
inline constexpr AssetId CloverId{Guid{0x6772617373747970ull, 2}};
inline constexpr AssetId GrassMeshId{Guid{0x67726173736d6573ull, 1}};

// 맡긴 작업이 모두 끝날 때까지 기다린다. 다음 Tick이 그 결과를 본다.
inline void WaitForGrassWorkers(const WorkerScheduler& workers) noexcept {
    while (workers.Stats().inFlight != 0) {
        platform::YieldThread();
    }
}

// 만들어진 grass 컴포넌트 하나다.
struct GrassShown {
    ObjectHandle component;
    int32 count = 0;
    bool visible = false;
    int32 endCull = 0;
    Vec3d location;
};

// 지형 하나와 그 component마다의 grass다. 바탕은 "Meadow" 하나이고 모든 곳의 weight가 1이다.
struct GrassRig {
    explicit GrassRig(WorkerScheduler* scheduler = nullptr, WorldKind kind = WorldKind::Editor,
                      const WorldSubsystemType* firstSubsystem = nullptr) noexcept
        : rig(firstSubsystem, scheduler, kind) {
        place.root =
            Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d(GrassScale, GrassScale, GrassScale));
    }

    // bases마다 component 하나인 지형을 만들고 grass를 넣는다. 카메라는 아직 없다.
    bool Start(Span<const IntVec2> bases) noexcept {
        if (!env.Ready() || !RegisterTerrainTypes(env.modules) || !rig.Ready()) {
            return false;
        }

        ObjectRegistry& registry = *env.source;
        auto made = NewPackage(registry, registry.OwnerAccess(), MeadowId, PackageKind::Editor);
        if (!made) {
            return false;
        }

        package = Move(made.Value());
        type = asset_test::Pointer<TerrainGrassType>(
            registry, asset_test::Make<TerrainGrassType>(
                          registry, GeneratedType<TerrainGrassType>::Id(), package.Handle(), ""));
        if (type == nullptr) {
            return false;
        }

        rig.scene.Connect();
        terrain = rig.Spawn(place, bases, components);
        if (!SetType(MeadowId, GrassDensity, GrassCull)) {
            return false;
        }

        for (const ObjectHandle component : components) {
            if (!SetMap(component, 255) || !SetTypes(component, MeadowId)) {
                return false;
            }
        }

        return true;
    }

    TerrainGrassSystem& Grass() noexcept {
        return rig.fixture.Subsystem()->Grass();
    }

    TerrainGrassSystemStats Stats() noexcept {
        return Grass().Stats();
    }

    // id를 variety 하나인 종류로 정한다.
    bool SetType(const AssetId& id, float density, float endCull, bool useGrid = true) noexcept {
        type->varieties.Clear();
        return AddVariety(density, endCull, useGrid) && Grass().UpdateType(id, *type).IsOk();
    }

    // type에 variety 하나를 더한다. 쓰려면 UpdateType을 부른다.
    bool AddVariety(float density, float endCull, bool useGrid) noexcept {
        TerrainGrassVariety variety(env.allocator);
        if (!variety.grassMesh.TryAssign(GrassMeshId, StringView())) {
            return false;
        }

        variety.grassDensity.defaultValue = density;
        variety.startCullDistance.defaultValue = endCull * 0.5f;
        variety.endCullDistance.defaultValue = endCull;
        variety.useGrid = useGrid;
        // 배치가 상자 시험의 자리와 어긋나지 않게 칸 가운데에 둔다.
        variety.placementJitter = 0.0f;
        return type->varieties.TryPushBack(Move(variety)).IsOk();
    }

    bool SetMap(ObjectHandle component, uint8 weight) noexcept {
        GrassMapInput input(SendQuads);
        if (!input.ok || !input.Add("Meadow", weight)) {
            return false;
        }

        auto made = input.Make();
        return made && rig.On(component,
                              [&](TerrainComponent& value) noexcept {
                                  return value.SetGrassMap(Move(made.Value()));
                              })
                           .IsOk();
    }

    bool SetTypes(ObjectHandle component, const AssetId& id) noexcept {
        Array<TerrainNamedGrassType> types(TerrainAllocator());
        return NameType(types, "Meadow", id) && rig.On(component,
                                                       [&](TerrainComponent& value) noexcept {
                                                           return value.SetGrassTypes(Move(types));
                                                       })
                                                    .IsOk();
    }

    // types에 이름 하나를 더한다.
    bool NameType(Array<TerrainNamedGrassType>& types, const char* name,
                  const AssetId& id) noexcept {
        TerrainNamedGrassType named(TerrainAllocator());
        named.name = rig.fixture.Intern(name);
        return named.grassType.TryAssign(id, StringView()) && types.TryPushBack(Move(named)).IsOk();
    }

    // 지형 root를 고친다.
    template <class Function>
    bool EditRoot(Function&& edit) noexcept {
        World& world = rig.GetWorld();
        auto root = world.With<TerrainProxy>(
            terrain, [](TerrainProxy& proxy) noexcept { return proxy.SceneRootHandle(); });
        return root && world.With<SceneComponent>(root.Value(), edit).IsOk();
    }

    // 다음 Tick부터 카메라 하나가 location에 있다.
    bool LookFrom(const Vec3d& location) noexcept {
        return rig.GetWorld().SetViewLocations(Span<const Vec3d>(&location, 1)).IsOk();
    }

    bool Tick(int32 count = 1) noexcept {
        for (int32 index = 0; index < count; ++index) {
            if (!rig.Tick()) {
                return false;
            }
        }

        return true;
    }

    // 콘솔 한 줄을 넣고 적용한다.
    bool Console(StringView line) noexcept {
        config::ConfigContext& context = rig.settings.Context();
        return context.ExecuteConsoleLine(line, {}).IsOk() && context.Sync().IsOk();
    }

    // grass Actor다. 없으면 null이다.
    ObjectHandle Actor() noexcept {
        ObjectHandle found;
        World& world = rig.GetWorld();
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            if (!world.IsPendingDestroy(actor) &&
                world.With<TerrainGrassActor>(actor, [](TerrainGrassActor&) noexcept {})) {
                found = actor;
            }
        });
        return found;
    }

    // 만들어진 grass를 추가 순서로 읽는다.
    Array<GrassShown> Shown() noexcept {
        static constexpr usize MaxComponents = 64;
        Array<GrassShown> shown(TerrainAllocator());
        ObjectHandle listed[MaxComponents];
        World& world = rig.GetWorld();
        const ObjectHandle actor = Actor();
        auto count = actor.IsNull() ? Result<uint32>::Success(0)
                                    : world.GetComponents(actor, Span<ObjectHandle>(listed));
        for (uint32 index = 0; count && index < count.Value() && index < MaxComponents; ++index) {
            if (world.IsPendingDestroy(listed[index])) {
                continue;
            }

            GrassShown item;
            item.component = listed[index];
            auto read = world.With<GrassInstancedStaticMeshComponent>(
                listed[index], [&](GrassInstancedStaticMeshComponent& value) noexcept {
                    item.count = value.GetInstanceCount();
                    item.visible = value.GetVisibleFlag();
                    item.endCull = value.InstanceEndCullDistance();
                    item.location = value.WorldLocation();
                });
            if (read) {
                SendMust(shown.TryPushBack(item));
            }
        }

        return shown;
    }

    int32 VisibleInstances() noexcept {
        int32 count = 0;
        for (const GrassShown& item : Shown()) {
            count += item.visible ? item.count : 0;
        }

        return count;
    }

    // 에셋 환경이 grass 종류 객체 하나를 갖고 SetType이 값을 바꿔 쓴다. World와 다른 Registry다.
    asset_test::AssetEnv env;
    RootRef<Package> package;
    TerrainGrassType* type = nullptr;
    SendRig rig;
    // Start가 만들 지형이다.
    SendTerrain place;
    Array<ObjectHandle> components{TerrainAllocator()};
    ObjectHandle terrain;
};

} // namespace rocks::test::terrain_grass_system
