#include "ProceduralMeshSceneWorld.h"

#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <DynamicMeshFramework/DynamicMeshComponent.generated.h>
#include <DynamicMeshFramework/DynamicMeshComponent.h>
#include <DynamicMeshFramework/DynamicMeshFrameworkModule.h>
#include <Material/EngineMaterialIds.h>
#include <Material/MaterialBase.generated.h>
#include <Object/SoftObjectRef.h>
#include <ProceduralMesh/ProceduralMeshComponent.generated.h>
#include <ProceduralMesh/ProceduralMeshComponent.h>
#include <ProceduralMesh/ProceduralMeshModule.h>
#include <World/Actor.generated.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLightComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// 장면 PM의 World다(Docs/Design/DynamicMesh 4.4절).
namespace sandbox {

using namespace rocks;

namespace {

constexpr ContextId ProceduralSceneContext{0x50524f43534e45ull, 1};
constexpr double ProceduralSceneStep = 1.0 / 60.0;
constexpr double ProceduralSceneMaxStep = 0.25;
constexpr uint32 ProceduralSceneMaxSteps = 8;
// 해의 world 회전(도)이다. 카메라 뒤 위에서 메시의 앞면(−X)을 비춘다.
constexpr double ProceduralSceneSunPitch = -30.0;
constexpr double ProceduralSceneSunYaw = 20.0;

// FlatSlot, LitSlot, AttributeSlot 차례다.
constexpr AssetId SlotMaterials[] = {AssetId{Guid{0x504d464c41540000ull, 1}},
                                     AssetId{Guid{0x504d4c4954000000ull, 2}},
                                     AssetId{Guid{0x504d415454520000ull, 3}}};

} // namespace

ProceduralMeshSceneWorld::ProceduralMeshSceneWorld(const ProceduralMeshSceneInput& input) noexcept
    : input_(input), types_(*input.host.allocator), modules_(types_, *input.host.allocator),
      materials_{{SlotMaterials[FlatSlot], input.flat},
                 {SlotMaterials[LitSlot], input.lit},
                 {SlotMaterials[AttributeSlot], input.attributes},
                 {EngineVertexColorMaterialId, input.vertexColor}},
      resources_(input.host.defaultMaterial, Span<const TerrainWorldSceneMaterial>(materials_)),
      arena_(*input.host.allocator) {
}

ProceduralMeshSceneWorld::~ProceduralMeshSceneWorld() noexcept {
    (void)Close();
}

Result<void> ProceduralMeshSceneWorld::Open() noexcept {
    if (auto registered = RegisterProceduralMeshTypes(modules_); !registered) {
        return registered;
    }

    if (auto registered = RegisterDynamicMeshFrameworkTypes(modules_); !registered) {
        return registered;
    }

    Allocator& allocator = *input_.host.allocator;
    auto connection = UniquePtr<RenderSceneConnection>::TryMake(allocator, allocator, resources_,
                                                                *input_.host.lane);
    if (!connection) {
        return Result<void>::Failure(connection.Error());
    }

    connection_ = Move(connection.Value());
    if (auto started = connection_->Start(); !started) {
        return started;
    }

    const WorldSubsystemType subsystems[] = {RenderSceneSubsystem::Type()};
    WorldDesc desc;
    desc.name = "SandboxProceduralMesh";
    desc.context = ProceduralSceneContext;
    desc.timeStep = {ProceduralSceneStep, ProceduralSceneMaxStep, ProceduralSceneMaxSteps};
    desc.subsystems = Span<const WorldSubsystemType>(subsystems);
    desc.kind = WorldKind::Game;
    desc.settings = input_.host.settings;
    auto world = UniquePtr<World>::TryMake(allocator, allocator, types_, desc);
    if (!world) {
        return Result<void>::Failure(world.Error());
    }

    world_ = Move(world.Value());
    if (auto initialized = world_->Initialize(); !initialized) {
        return initialized;
    }

    auto* scene = world_->GetSubsystem<RenderSceneSubsystem>();
    if (scene == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto attached = scene->AttachConnection(connection_.Get()); !attached) {
        return attached;
    }

    if (auto lit = AddSun(); !lit) {
        return lit;
    }

    auto main = AddMesh<ProceduralMeshComponent>(Span<const AssetId>(SlotMaterials));
    if (!main) {
        return Result<void>::Failure(main.Error());
    }

    auto visitor = AddMesh<ProceduralMeshComponent>(Span<const AssetId>(SlotMaterials, 1));
    if (!visitor) {
        return Result<void>::Failure(visitor.Error());
    }

    main_ = main.Value();
    visitor_ = visitor.Value();
    return world_->BeginPlay();
}

Result<void> ProceduralMeshSceneWorld::AddSun() noexcept {
    auto sun = world_->SpawnActorDeferred<DirectionalLight>(SpawnParams::At(Transform::Identity()));
    if (!sun) {
        return Result<void>::Failure(sun.Error());
    }

    auto root = world_->With<Actor>(sun.Value(),
                                    [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    if (auto set = world_->With<DirectionalLightComponent>(
            root.Value(),
            [](DirectionalLightComponent& light) noexcept -> Result<void> {
                light.SetMobility(ComponentMobility::Movable);
                if (auto shadows = light.SetCastShadows(false); !shadows) {
                    return shadows;
                }

                return light.SetRelativeRotation(
                    Rotator<double>(ProceduralSceneSunPitch, ProceduralSceneSunYaw, 0.0)
                        .ToQuaternion());
            });
        !set) {
        return set;
    }

    return world_->FinishSpawning(sun.Value());
}

Result<ObjectHandle> ProceduralMeshSceneWorld::AddDynamicMesh() noexcept {
    return AddMesh<DynamicMeshComponent>(Span<const AssetId>(SlotMaterials));
}

AssetId ProceduralMeshSceneWorld::MaterialOf(uint32 slot) noexcept {
    return SlotMaterials[slot];
}

template <typename Component>
Result<ObjectHandle> ProceduralMeshSceneWorld::AddMesh(Span<const AssetId> materials) noexcept {
    auto actor = world_->SpawnActor<Actor>();
    if (!actor) {
        return actor;
    }

    auto added = world_->AddComponent<Component>(actor.Value());
    if (!added) {
        return added;
    }

    auto set =
        world_->With<Component>(added.Value(), [&](Component& mesh) noexcept -> Result<void> {
            for (usize slot = 0; slot < materials.Size(); ++slot) {
                SoftObjectRef<MaterialBase> material(*input_.host.allocator);
                material.asset = materials[slot];
                if (auto assigned = mesh.SetMaterial(static_cast<int32>(slot), material);
                    !assigned) {
                    return assigned;
                }
            }

            return Result<void>::Success();
        });
    return set ? Move(added) : Result<ObjectHandle>::Failure(set.Error());
}

Result<void> ProceduralMeshSceneWorld::Create(ObjectHandle mesh, int32 section,
                                              const ProceduralMeshStreams& streams,
                                              Span<const uint32> indices) noexcept {
    return world_->With<ProceduralMeshComponent>(
        mesh, [&](ProceduralMeshComponent& value) noexcept {
            return value.CreateMeshSection(section, streams, indices);
        });
}

Result<void> ProceduralMeshSceneWorld::Update(ObjectHandle mesh, int32 section,
                                              const ProceduralMeshStreams& streams) noexcept {
    return world_->With<ProceduralMeshComponent>(
        mesh, [&](ProceduralMeshComponent& value) noexcept {
            return value.UpdateMeshSection(section, streams);
        });
}

Result<void> ProceduralMeshSceneWorld::Show(ObjectHandle mesh, int32 section,
                                            bool visible) noexcept {
    return world_->With<ProceduralMeshComponent>(
        mesh, [&](ProceduralMeshComponent& value) noexcept {
            return value.SetMeshSectionVisible(section, visible);
        });
}

Result<void> ProceduralMeshSceneWorld::BuildFrame(const render::ViewDesc& view,
                                                  RenderSceneFrame& frame) noexcept {
    if (auto reset = arena_.Reset(); !reset) {
        return reset;
    }

    if (auto ticked = world_->Tick(ProceduralSceneStep); !ticked) {
        return ticked;
    }

    view_ = view;
    connection_->Update();
    return connection_->BuildFrame(arena_, &ProceduralMeshSceneWorld::ProvideView, this, frame);
}

void ProceduralMeshSceneWorld::Commit(bool accepted) noexcept {
    connection_->Commit(accepted);
}

Result<void> ProceduralMeshSceneWorld::Close() noexcept {
    Result<void> closed = Result<void>::Success();
    if (world_) {
        closed = world_->Shutdown();
        world_.Reset();
    }

    connection_.Reset();
    auto unregistered = modules_.Unregister();
    return closed ? Move(unregistered) : Move(closed);
}

uint32 ProceduralMeshSceneWorld::ProvideView(void* user, World& world,
                                             Span<render::ViewDesc> out) noexcept {
    (void)world;
    // World 시계 시간은 연결이 채운 값을 둔다.
    const render::ViewDesc clock = out[0];
    out[0] = static_cast<const ProceduralMeshSceneWorld*>(user)->view_;
    out[0].time = clock.time;
    out[0].realTime = clock.realTime;
    out[0].deltaTime = clock.deltaTime;
    return 1;
}

} // namespace sandbox
