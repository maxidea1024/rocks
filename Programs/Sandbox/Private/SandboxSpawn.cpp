#include "SandboxSpawn.h"

#include <Core/Memory/SystemAllocator.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <World/Actor.generated.h>
#include <World/Environment/HeightFog.generated.h>
#include <World/Environment/HeightFog.h>
#include <World/Environment/HeightFogComponent.generated.h>
#include <World/Environment/SkyAtmosphere.generated.h>
#include <World/Environment/SkyAtmosphere.h>
#include <World/Environment/SkyAtmosphereComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/SkyLight.generated.h>
#include <World/Lights/SkyLight.h>
#include <World/Lights/SkyLightComponent.generated.h>
#include <World/Lights/SkyLightComponent.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace sandbox {

rocks::Result<void> SpawnMesh(rocks::World& world, rocks::AssetId mesh, const rocks::Transform& at,
                              rocks::AssetId material) noexcept {
    auto actor = world.SpawnActorDeferred<rocks::StaticMeshActor>(rocks::SpawnParams::At(at));
    if (!actor) {
        return rocks::Result<void>::Failure(actor.Error());
    }

    auto root = world.With<rocks::StaticMeshActor>(
        actor.Value(),
        [](rocks::StaticMeshActor& value) noexcept { return value.StaticMeshComponentHandle(); });
    if (!root) {
        return rocks::Result<void>::Failure(root.Error());
    }

    rocks::SystemAllocator allocator;
    rocks::SoftObjectRef<rocks::StaticMesh> reference(allocator);
    reference.asset = mesh;
    rocks::SoftObjectRef<rocks::MaterialBase> materialReference(allocator);
    materialReference.asset = material;
    auto set = world.With<rocks::StaticMeshComponent>(
        root.Value(), [&](rocks::StaticMeshComponent& component) noexcept {
            if (auto meshSet = component.SetStaticMesh(reference); !meshSet) {
                return meshSet;
            }

            return material.IsNull() ? rocks::Result<void>::Success()
                                     : component.SetMaterial(0, materialReference);
        });
    if (!set) {
        (void)world.DestroyActor(actor.Value());
        return set;
    }

    return world.FinishSpawning(actor.Value());
}

rocks::Result<void> SpawnSkyEnvironment(rocks::World& world) noexcept {
    const rocks::SpawnParams origin = rocks::SpawnParams::At(rocks::Transform::Identity());
    if (auto fog = world.SpawnActor<rocks::HeightFog>(origin); !fog) {
        return rocks::Result<void>::Failure(fog.Error());
    }

    if (auto sky = world.SpawnActor<rocks::SkyAtmosphere>(origin); !sky) {
        return rocks::Result<void>::Failure(sky.Error());
    }

    // sky light(UE 기본 구성: real-time capture, 컴포넌트 기본 Stationary)다.
    auto skyLight = world.SpawnActorDeferred<rocks::SkyLight>(origin);
    if (!skyLight) {
        return rocks::Result<void>::Failure(skyLight.Error());
    }

    rocks::ObjectHandle skyRoot;
    if (auto found = world.With<rocks::Actor>(
            skyLight.Value(),
            [&skyRoot](rocks::Actor& actor) noexcept { skyRoot = actor.RootComponent(); });
        !found) {
        return rocks::Result<void>::Failure(found.Error());
    }

    rocks::Result<void> realTime = rocks::Result<void>::Success();
    if (auto set = world.With<rocks::SkyLightComponent>(
            skyRoot,
            [&realTime](rocks::SkyLightComponent& component) noexcept {
                realTime = component.SetRealTimeCapture(true);
            });
        !set || !realTime) {
        return rocks::Result<void>::Failure(!set ? set.Error() : realTime.Error());
    }

    return world.FinishSpawning(skyLight.Value());
}

} // namespace sandbox
