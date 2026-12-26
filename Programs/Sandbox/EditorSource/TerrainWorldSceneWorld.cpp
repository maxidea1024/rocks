#include "TerrainWorldSceneWorld.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Collision/TerrainCollisionSource.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainCreate.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <TerrainTools/World/TerrainWorldMerge.h>
#include <TerrainTools/World/TerrainWorldRenderData.h>
#include <World/Actor.generated.h>
#include <World/Environment/SkyAtmosphere.generated.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/Lights/SkyLight.generated.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

#include <stdio.h>

// 장면 TW의 World다(Docs/Design/Terrain 3.10.4절).
namespace sandbox {

using namespace rocks;

namespace {

constexpr ContextId TerrainWorldContext{0x5445525241494e57ull, 1};
constexpr double TerrainWorldStep = 1.0 / 60.0;
constexpr double TerrainWorldMaxStep = 0.25;
constexpr uint32 TerrainWorldMaxSteps = 8;
// 해의 world 회전(도)이다.
constexpr double TerrainWorldSunPitch = -32.0;
constexpr double TerrainWorldSunYaw = 100.0;

// 칠 layer가 없는 지형의 섞기 값 소스다(물으면 NotFound).
class TerrainWorldNoPaintLayers final : public TerrainPaintLayerSource {
public:
    Result<void> Find(const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept override {
        (void)layerInfo;
        (void)out;
        return Result<void>::Failure(ErrorCode::NotFound);
    }
};

// 칠 layer와 물리 재질이 없는 지형의 충돌 값 소스다(물으면 NotFound).
class TerrainWorldNoCollisionAssets final : public TerrainCollisionSource {
public:
    Result<void> FindLayer(const AssetId& layerInfo, TerrainCollisionLayer& out) noexcept override {
        (void)layerInfo;
        (void)out;
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<void> FindBodyMaterial(const AssetId& physicalMaterial,
                                  BodyMaterial& out) noexcept override {
        (void)physicalMaterial;
        (void)out;
        return Result<void>::Failure(ErrorCode::NotFound);
    }
};

Result<ObjectHandle> TerrainWorldRootOf(World& world, ObjectHandle actor) noexcept {
    return world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
}

} // namespace

TerrainWorldSceneWorld::TerrainWorldSceneWorld(const TerrainWorldSceneInput& input) noexcept
    : input_(input), types_(*input.allocator), modules_(types_, *input.allocator),
      names_(*input.allocator), resources_(input.defaultMaterial), arena_(*input.allocator) {
}

TerrainWorldSceneWorld::~TerrainWorldSceneWorld() noexcept {
    (void)Close();
    if (!names_.Shutdown()) {
        printf("    scene TW could not close its name pool\n");
    }
}

Result<void> TerrainWorldSceneWorld::Open() noexcept {
    if (auto named = names_.Initialize(); !named) {
        return named;
    }

    if (auto registered = RegisterWorldIntegrationTypes(modules_); !registered) {
        return registered;
    }

    if (auto registered = RegisterTerrainTypes(modules_); !registered) {
        return registered;
    }

    auto connection = UniquePtr<RenderSceneConnection>::TryMake(
        *input_.allocator, *input_.allocator, resources_, *input_.lane);
    if (!connection) {
        return Result<void>::Failure(connection.Error());
    }

    connection_ = Move(connection.Value());
    if (auto started = connection_->Start(); !started) {
        return started;
    }

    const WorldSubsystemType subsystems[] = {RenderSceneSubsystem::Type(),
                                             TerrainWorldSubsystem::Type()};
    WorldDesc desc;
    desc.name = "SandboxTerrainWorld";
    desc.context = TerrainWorldContext;
    desc.timeStep = {TerrainWorldStep, TerrainWorldMaxStep, TerrainWorldMaxSteps};
    desc.objects.names = &names_;
    desc.subsystems = Span<const WorldSubsystemType>(subsystems);
    desc.kind = WorldKind::Editor;
    desc.settings = input_.settings;
    auto world = UniquePtr<World>::TryMake(*input_.allocator, *input_.allocator, types_, desc);
    if (!world) {
        return Result<void>::Failure(world.Error());
    }

    world_ = Move(world.Value());
    if (auto initialized = world_->Initialize(); !initialized) {
        return initialized;
    }

    auto* scene = world_->GetSubsystem<RenderSceneSubsystem>();
    return scene != nullptr ? scene->AttachConnection(connection_.Get())
                            : Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> TerrainWorldSceneWorld::AddTerrain(const TerrainCreateParams& params,
                                                Span<const uint16> heights, float lod0ScreenSize,
                                                Span<const int32> forcedLods) noexcept {
    World& world = *world_;
    TerrainDiscardChangeSink sink;
    auto terrain = CreateTerrain(world, params, heights, sink);
    if (!terrain) {
        return Result<void>::Failure(terrain.Error());
    }

    // heightmap이 아직 없어 렌더 값을 보내기 전이다 — 필드만 쓰면 된다(강제 LOD도 같다).
    auto guid = world.With<Terrain>(terrain.Value(), [&](Terrain& value) noexcept {
        value.lod0ScreenSize = lod0ScreenSize;
        return value.terrainGuid;
    });
    if (!guid) {
        return Result<void>::Failure(guid.Error());
    }

    if (!forcedLods.IsEmpty()) {
        const TerrainInfo* info =
            world.GetSubsystem<TerrainWorldSubsystem>()->FindInfo(guid.Value());
        Array<ObjectHandle> components(*input_.allocator);
        if (info == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (auto listed = info->ComponentsInRowMajorOrder(components); !listed) {
            return listed;
        }

        if (components.Size() != forcedLods.Size()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize index = 0; index < components.Size(); ++index) {
            if (auto set = world.With<TerrainComponent>(
                    components[index],
                    [&](TerrainComponent& value) noexcept { value.forcedLod = forcedLods[index]; });
                !set) {
                return set;
            }
        }
    }

    TerrainWorldNoPaintLayers paintLayers;
    TerrainWorldNoCollisionAssets collision;
    auto merged =
        TerrainWorldMerge::Process(world, guid.Value(), paintLayers, collision, world.Access());
    if (!merged) {
        return Result<void>::Failure(merged.Error());
    }

    auto built = TerrainWorldRenderData::Process(world, guid.Value());
    return built ? Result<void>::Success() : Result<void>::Failure(built.Error());
}

Result<void> TerrainWorldSceneWorld::AddSky() noexcept {
    World& world = *world_;
    const SpawnParams origin = SpawnParams::At(Transform::Identity());
    if (auto sky = world.SpawnActor<SkyAtmosphere>(origin); !sky) {
        return Result<void>::Failure(sky.Error());
    }

    auto sun = world.SpawnActorDeferred<DirectionalLight>(origin);
    if (!sun) {
        return Result<void>::Failure(sun.Error());
    }

    auto sunRoot = TerrainWorldRootOf(world, sun.Value());
    if (!sunRoot) {
        return Result<void>::Failure(sunRoot.Error());
    }

    auto sunSet = world.With<DirectionalLightComponent>(
        sunRoot.Value(), [](DirectionalLightComponent& value) noexcept -> Result<void> {
            value.SetMobility(ComponentMobility::Movable);
            if (auto atmosphere = value.SetAtmosphereSunLight(true); !atmosphere) {
                return atmosphere;
            }

            return value.SetRelativeRotation(
                Rotator<double>(TerrainWorldSunPitch, TerrainWorldSunYaw, 0.0).ToQuaternion());
        });
    if (!sunSet) {
        return sunSet;
    }

    if (auto finished = world.FinishSpawning(sun.Value()); !finished) {
        return finished;
    }

    auto light = world.SpawnActorDeferred<SkyLight>(origin);
    if (!light) {
        return Result<void>::Failure(light.Error());
    }

    auto lightRoot = TerrainWorldRootOf(world, light.Value());
    if (!lightRoot) {
        return Result<void>::Failure(lightRoot.Error());
    }

    if (auto set = world.With<SkyLightComponent>(
            lightRoot.Value(),
            [](SkyLightComponent& value) noexcept { return value.SetRealTimeCapture(true); });
        !set) {
        return set;
    }

    return world.FinishSpawning(light.Value());
}

Result<void> TerrainWorldSceneWorld::BuildFrame(const render::ViewDesc& view,
                                                RenderSceneFrame& frame) noexcept {
    if (auto reset = arena_.Reset(); !reset) {
        return reset;
    }

    if (auto ticked = world_->Tick(TerrainWorldStep); !ticked) {
        return ticked;
    }

    view_ = view;
    connection_->Update();
    return connection_->BuildFrame(arena_, &TerrainWorldSceneWorld::ProvideView, this, frame);
}

void TerrainWorldSceneWorld::Commit(bool accepted) noexcept {
    connection_->Commit(accepted);
}

Result<void> TerrainWorldSceneWorld::Close() noexcept {
    Result<void> closed = Result<void>::Success();
    if (world_) {
        closed = world_->Shutdown();
        world_.Reset();
    }

    connection_.Reset();
    auto unregistered = modules_.Unregister();
    return closed ? Move(unregistered) : Move(closed);
}

uint32 TerrainWorldSceneWorld::ProvideView(void* user, World& world,
                                           Span<render::ViewDesc> out) noexcept {
    (void)world;
    // World 시계 시간은 연결이 채운 값을 둔다.
    const render::ViewDesc clock = out[0];
    out[0] = static_cast<const TerrainWorldSceneWorld*>(user)->view_;
    out[0].time = clock.time;
    out[0].realTime = clock.realTime;
    out[0].deltaTime = clock.deltaTime;
    return 1;
}

} // namespace sandbox
