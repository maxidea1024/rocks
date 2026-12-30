#include "TextureStreamingShowcase.h"

#include "SandboxSpawn.h"
#include "TextureStreamingPanels.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameDirector.h>
#include <World/Actor.generated.h>
#include <World/Lights/DirectionalLight.generated.h>
#include <World/Lights/DirectionalLight.h>
#include <World/PostProcess/PostProcessComponent.generated.h>
#include <World/PostProcess/PostProcessComponent.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

namespace sandbox {

using namespace rocks;

namespace TextureStreamingShowcase_cpp {

namespace {

constexpr LogCategory LogTextureStreamingShowcase{"Sandbox.TextureStreaming"};

// 메시의 한 변(cm)이다.
constexpr double PanelMeshSize = 100.0;
constexpr double InstanceScale = 4.0;
// Masked 판에서 뒤의 벽까지의 거리(cm)다. 판의 칸 하나(25 cm)보다 조금 길어 그림자가 옆 칸의
// 구멍으로 보인다.
constexpr double WallDistance = 30.0;
// 노출을 고정하는 밝기(EV100)다. 발광 1인 판이 어둡거나 하얗게 날지 않는다.
constexpr float FixedExposure = 0.0f;

Result<void> Fail(ErrorCode code) noexcept {
    return Result<void>::Failure(code);
}

Result<AssetId> FindAsset(const AssetManager& manager, StringView folder, StringView name,
                          StringView suffix) noexcept {
    char text[160];
    FixedStringBuilder path{Span<char>(text)};
    if (!path.TryAppendFormat("/Game/TextureStreaming/{}/{}{}", folder, name, suffix)) {
        return Result<AssetId>::Failure(ErrorCode::CapacityExceeded);
    }

    auto found = manager.FindByPath(path.View());
    if (!found) {
        Log::Error(LogTextureStreamingShowcase,
                   "Texture streaming asset {Path} was not found ({Error}); cook "
                   "Programs/Sandbox/TestContent",
                   path.View(), ErrorCodeName(found.Error()));
    }

    return found;
}

Transform PlaceOf(const TextureStreamingPanel& panel) noexcept {
    Transform at = Transform::Identity();
    at.translation = Vec3d(panel.x, panel.y, panel.z);
    // pitch를 내리면 위가 멀어진다.
    at.rotation = Rotator<double>(-panel.tilt, 0.0, 0.0).ToQuaternion();
    const double scale = panel.size / PanelMeshSize;
    at.scale = Vec3d(scale, scale, scale);
    return at;
}

Result<void> SpawnInstanced(World& world, AssetId mesh, AssetId material, Transform at) noexcept {
    at.scale = at.scale * (1.0 / InstanceScale);
    auto actor = world.SpawnActor<Actor>(SpawnParams::At(Transform::Identity()));
    if (!actor) {
        return Fail(actor.Error());
    }

    auto component = world.AddComponent<InstancedStaticMeshComponent>(actor.Value());
    if (!component) {
        return Fail(component.Error());
    }

    SystemAllocator allocator;
    SoftObjectRef<StaticMesh> meshReference(allocator);
    meshReference.asset = mesh;
    SoftObjectRef<MaterialBase> materialReference(allocator);
    materialReference.asset = material;
    return world.With<InstancedStaticMeshComponent>(
        component.Value(), [&](InstancedStaticMeshComponent& instances) noexcept {
            instances.SetMobility(ComponentMobility::Movable);
            Result<void> set = instances.SetRelativeTransform(at);
            if (set) {
                set = instances.SetStaticMesh(meshReference);
            }

            if (set) {
                set = instances.SetMaterial(0, materialReference);
            }

            if (set) {
                Transform instance = Transform::Identity();
                instance.scale = Vec3d(InstanceScale, InstanceScale, InstanceScale);
                auto added = instances.AddInstance(instance);
                set = added ? Result<void>::Success() : Fail(added.Error());
            }

            return set;
        });
}

Result<void> SpawnWall(World& world, const AssetManager& manager, AssetId mesh,
                       const Transform& panel) noexcept {
    auto material = FindAsset(manager, "Materials", "M_StreamWall", StringView());
    if (!material) {
        return Fail(material.Error());
    }

    Transform wall = panel;
    // 화면에서 판과 같은 칸을 채우도록 거리만큼 키우고 민다.
    const double grow = (panel.translation.x + WallDistance) / panel.translation.x;
    wall.translation = panel.translation * grow;
    wall.scale = panel.scale * grow;
    if (auto spawned = SpawnMesh(world, mesh, wall, material.Value()); !spawned) {
        return spawned;
    }

    return SpawnLight<DirectionalLight>(world, Vec3d(), Rotator<double>(-20.0, 40.0, 0.0));
}

Result<void> SpawnPanels(World& world, const AssetManager& manager, bool whole) noexcept {
    auto mesh = FindAsset(manager, "Meshes", "SM_StreamPanel", StringView());
    auto polyte = FindAsset(manager, "Meshes", "SM_StreamPanelPolyte", StringView());
    if (!mesh || !polyte) {
        return Fail(!mesh ? mesh.Error() : polyte.Error());
    }

    for (const TextureStreamingPanel& panel : TextureStreamingPanels) {
        char text[64];
        FixedStringBuilder name{Span<char>(text)};
        if (!name.TryAppendFormat("M_Stream{}", StringView(panel.name))) {
            return Fail(ErrorCode::CapacityExceeded);
        }

        auto material = FindAsset(manager, "Materials", name.View(),
                                  whole ? StringView("_Whole") : StringView());
        if (!material) {
            return Fail(material.Error());
        }

        const Transform at = PlaceOf(panel);
        const bool isPolyte = panel.place == TextureStreamingPlace::Polyte;
        Result<void> spawned =
            panel.place == TextureStreamingPlace::Instanced
                ? SpawnInstanced(world, mesh.Value(), material.Value(), at)
                : SpawnMesh(world, isPolyte ? polyte.Value() : mesh.Value(), at, material.Value());
        if (spawned && panel.place == TextureStreamingPlace::Masked) {
            spawned = SpawnWall(world, manager, mesh.Value(), at);
        }

        if (!spawned) {
            return spawned;
        }
    }

    return Result<void>::Success();
}

// 노출을 고정하고 bloom과 vignette를 끈다. 자동 노출이면 한 판이 흐려질 때 다른 판의 밝기도 바뀌고,
// vignette가 있으면 자리가 다른 판의 색을 견줄 수 없다.
Result<void> SpawnFixedView(World& world) noexcept {
    auto actor = world.SpawnActor<Actor>();
    if (!actor) {
        return Fail(actor.Error());
    }

    auto post = world.AddComponent<PostProcessComponent>(actor.Value());
    if (!post) {
        return Fail(post.Error());
    }

    PostProcessSettings settings;
    settings.overrideBloomIntensity = true;
    settings.bloomIntensity = 0.0f;
    settings.overrideVignetteIntensity = true;
    settings.vignetteIntensity = 0.0f;
    settings.overrideAutoExposureMinBrightness = true;
    settings.autoExposureMinBrightness = FixedExposure;
    settings.overrideAutoExposureMaxBrightness = true;
    settings.autoExposureMaxBrightness = FixedExposure;
    settings.overrideAutoExposureBias = true;
    settings.autoExposureBias = 0.0f;
    return world.With<PostProcessComponent>(post.Value(),
                                            [&settings](PostProcessComponent& component) noexcept {
                                                component.SetUnbound(true);
                                                return component.SetSettings(settings);
                                            });
}

} // namespace

} // namespace TextureStreamingShowcase_cpp

Result<void> PopulateTextureStreaming(World& world, bool whole) noexcept {
    using namespace TextureStreamingShowcase_cpp;
    const auto* assets = world.GetSubsystem<ComponentAssetLoader>();
    const AssetManager* manager = assets != nullptr ? assets->Manager() : nullptr;
    if (manager == nullptr) {
        Log::Error(LogTextureStreamingShowcase,
                   "The texture streaming scene needs the engine asset "
                   "manager (cooked content); the world has none");
        return Fail(ErrorCode::NotFound);
    }

    if (auto start = world.SpawnActor<PlayerStart>(SpawnParams::At(Transform::Identity()));
        !start) {
        return Fail(start.Error());
    }

    if (auto view = SpawnFixedView(world); !view) {
        return view;
    }

    return SpawnPanels(world, *manager, whole);
}

} // namespace sandbox
