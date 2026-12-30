#include "SkyCarrierSpawn.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <World/Actor.generated.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponentBase.generated.h>
#include <World/Lights/LocalLightComponent.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.generated.h>
#include <World/Movement/RotatingMovementComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace sandbox::sky_carrier {

namespace {

inline constexpr rocks::LogCategory LogSkyCarrier{"Sandbox.SkyCarrier"};

constexpr rocks::StringView NoCollisionProfile = "NoCollision";

rocks::Result<void> Attach(rocks::World& world, rocks::ObjectHandle root,
                           rocks::ObjectHandle parent) noexcept {
    if (parent.IsNull()) {
        return rocks::Result<void>::Success();
    }

    return world.With<rocks::SceneComponent>(
        root,
        [parent](rocks::SceneComponent& component) noexcept { return component.AttachTo(parent); });
}

// 메시 하나를 충돌 없이 두고 그 Actor를 돌려준다.
rocks::Result<rocks::ObjectHandle> SpawnMesh(rocks::World& world, rocks::AssetId mesh,
                                             const rocks::Transform& at,
                                             rocks::ComponentMobility mobility) noexcept {
    using Spawned = rocks::Result<rocks::ObjectHandle>;
    auto actor = world.SpawnActorDeferred<rocks::StaticMeshActor>(rocks::SpawnParams::At(at));
    if (!actor) {
        return Spawned::Failure(actor.Error());
    }

    auto root = RootOf(world, actor.Value());
    if (!root) {
        return root;
    }

    rocks::SystemAllocator allocator;
    rocks::SoftObjectRef<rocks::StaticMesh> reference(allocator);
    reference.asset = mesh;
    rocks::Result<void> set = world.With<rocks::StaticMeshComponent>(
        root.Value(), [&reference, mobility](rocks::StaticMeshComponent& component) noexcept {
            component.SetMobility(mobility);
            if (auto quiet = component.SetCollisionProfileName(NoCollisionProfile); !quiet) {
                return quiet;
            }

            return component.SetStaticMesh(reference);
        });
    if (!set) {
        (void)world.DestroyActor(actor.Value());
        return Spawned::Failure(set.Error());
    }

    if (auto finished = world.FinishSpawning(actor.Value()); !finished) {
        return Spawned::Failure(finished.Error());
    }

    return Spawned::Success(actor.Value());
}

} // namespace

rocks::Result<void> Fail(rocks::ErrorCode code) noexcept {
    return rocks::Result<void>::Failure(code);
}

rocks::AssetId FindAsset(const rocks::AssetManager& manager, rocks::StringView path) noexcept {
    auto found = manager.FindByPath(path);
    if (!found) {
        rocks::Log::Error(LogSkyCarrier,
                          "Sky carrier asset {Path} was not found ({Error}); its place stays empty "
                          "(cook Programs/Sandbox/SkyCarrierContent)",
                          path, rocks::ErrorCodeName(found.Error()));
        return rocks::AssetId{};
    }

    return found.Value();
}

rocks::Transform Placed(const rocks::Vec3d& location, const rocks::Rotator<double>& rotation,
                        double scale) noexcept {
    rocks::Transform at = rocks::Transform::Identity();
    at.translation = location;
    at.rotation = rotation.ToQuaternion();
    at.scale = rocks::Vec3d(scale, scale, scale);
    return at;
}

rocks::Result<rocks::ObjectHandle> RootOf(rocks::World& world, rocks::ObjectHandle actor) noexcept {
    return world.With<rocks::Actor>(
        actor, [](rocks::Actor& value) noexcept { return value.RootComponent(); });
}

rocks::Result<rocks::ObjectHandle> SpawnPart(rocks::World& world, rocks::AssetId mesh,
                                             const rocks::Transform& at, rocks::ObjectHandle parent,
                                             const rocks::Rotator<double>& rate) noexcept {
    using Root = rocks::Result<rocks::ObjectHandle>;
    if (mesh.IsNull()) {
        return Root::Success(rocks::ObjectHandle{});
    }

    auto actor = SpawnMesh(world, mesh, at, rocks::ComponentMobility::Movable);
    if (!actor) {
        return actor;
    }

    auto root = RootOf(world, actor.Value());
    if (!root) {
        return root;
    }

    if (auto attached = Attach(world, root.Value(), parent); !attached) {
        return Root::Failure(attached.Error());
    }

    if (rate.pitch != 0.0 || rate.yaw != 0.0 || rate.roll != 0.0) {
        auto spin = world.AddComponent<rocks::RotatingMovementComponent>(actor.Value());
        if (!spin) {
            return Root::Failure(spin.Error());
        }

        rocks::Result<void> turning = world.With<rocks::RotatingMovementComponent>(
            spin.Value(), [&rate](rocks::RotatingMovementComponent& movement) noexcept {
                return movement.SetRotationRate(rate);
            });
        if (!turning) {
            return Root::Failure(turning.Error());
        }
    }

    return root;
}

rocks::Result<rocks::ObjectHandle> SpawnFixedPart(rocks::World& world, rocks::AssetId mesh,
                                                  const rocks::Transform& at) noexcept {
    if (mesh.IsNull()) {
        return rocks::Result<rocks::ObjectHandle>::Success(rocks::ObjectHandle{});
    }

    auto actor = SpawnMesh(world, mesh, at, rocks::ComponentMobility::Static);
    if (!actor) {
        return actor;
    }

    return RootOf(world, actor.Value());
}

rocks::Result<rocks::ObjectHandle> SpawnLamp(rocks::World& world, const Lamp& lamp,
                                             const rocks::Vec3d& at,
                                             rocks::ObjectHandle parent) noexcept {
    using Root = rocks::Result<rocks::ObjectHandle>;
    auto actor = world.SpawnActorDeferred<rocks::PointLight>(rocks::SpawnParams::At(Placed(at)));
    if (!actor) {
        return Root::Failure(actor.Error());
    }

    auto root = RootOf(world, actor.Value());
    if (!root) {
        return root;
    }

    rocks::Result<void> set = world.With<rocks::PointLightComponent>(
        root.Value(), [&lamp](rocks::PointLightComponent& light) noexcept {
            light.SetMobility(rocks::ComponentMobility::Movable);
            rocks::Result<void> result = light.SetIntensityUnits(rocks::LightUnits::Candelas);
            if (result) {
                result = light.SetIntensity(lamp.candelas);
            }

            if (result) {
                result = light.SetLightColor(lamp.color);
            }

            if (result) {
                result = light.SetAttenuationRadius(lamp.radius);
            }

            if (result) {
                result = light.SetSourceRadius(lamp.sourceRadius);
            }

            if (result) {
                result = light.SetCastShadows(false);
            }

            return result;
        });
    if (set) {
        set = world.FinishSpawning(actor.Value());
    }

    if (set) {
        set = Attach(world, root.Value(), parent);
    }

    return set ? rocks::Move(root) : Root::Failure(set.Error());
}

} // namespace sandbox::sky_carrier
