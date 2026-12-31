#include "SkyCarrierCrew.h"

#include "SkyCarrierLayout.h"
#include "SkyCarrierMotion.h"
#include "SkyCarrierSpawn.h"

#include <Core/Memory/SystemAllocator.h>
#include <World/World.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.generated.h>
#include <WorldIntegration/Actors/SkeletalMeshActor.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

namespace sandbox::sky_carrier {

namespace {

constexpr rocks::StringView CrewMeshPath = "/Game/SkyCarrier/Meshes/SK_CarrierCrew";
constexpr rocks::StringView NoCollisionProfile = "NoCollision";

// 역할 하나의 클립과 재질이다(SkyCarrierCrewSpots의 순서). 재질은 메시의 슬롯 순서로 천, 장비다.
struct Role {
    rocks::StringView clip;
    rocks::StringView materials[2];
};

constexpr Role Roles[] = {{"/Game/SkyCarrier/Meshes/SK_CarrierCrew_Animation_0",
                           {"/Game/SkyCarrier/Materials/MI_CrewCloth_Shooter",
                            "/Game/SkyCarrier/Materials/MI_CrewGear_Shooter"}},
                          {"/Game/SkyCarrier/Meshes/SK_CarrierCrew_Animation_1",
                           {"/Game/SkyCarrier/Materials/MI_CrewCloth_Director",
                            "/Game/SkyCarrier/Materials/MI_CrewGear_Director"}},
                          {"/Game/SkyCarrier/Meshes/SK_CarrierCrew_Animation_2",
                           {"/Game/SkyCarrier/Materials/MI_CrewCloth_Checker",
                            "/Game/SkyCarrier/Materials/MI_CrewGear_Checker"}}};

static_assert(sizeof(Roles) / sizeof(Roles[0]) ==
              sizeof(SkyCarrierCrewSpots) / sizeof(SkyCarrierCrewSpots[0]));

rocks::Result<void> Dress(rocks::SkeletalMeshComponent& component, rocks::AssetId mesh,
                          rocks::AssetId clip, const rocks::AssetId (&materials)[2]) noexcept {
    rocks::SystemAllocator allocator;
    rocks::SoftObjectRef<rocks::SkinnedAsset> body(allocator);
    body.asset = mesh;
    rocks::SoftObjectRef<rocks::AnimationAsset> performance(allocator);
    performance.asset = clip;
    component.SetMobility(rocks::ComponentMobility::Movable);
    rocks::Result<void> result = component.SetCollisionProfileName(NoCollisionProfile);
    if (result) {
        result = component.SetSkinnedAsset(body);
    }

    for (rocks::int32 slot = 0; result && slot < 2; ++slot) {
        rocks::SoftObjectRef<rocks::MaterialBase> material(allocator);
        material.asset = materials[slot];
        if (!material.asset.IsNull()) {
            result = component.SetMaterial(slot, material);
        }
    }

    // 시각은 SkyCarrierMotion이 정하므로 스스로 나아가지 않는다.
    component.SetAnimationMode(rocks::AnimationMode::AnimationSingleNode);
    component.SetInitialLooping(true);
    component.SetInitialPlaying(false);
    if (!result) {
        return result;
    }

    return component.SetAnimationToPlay(performance);
}

} // namespace

rocks::Result<void> SpawnCrew(rocks::World& world, const rocks::AssetManager& manager,
                              rocks::ObjectHandle ship, rocks::ObjectHandle motion) noexcept {
    const rocks::AssetId mesh = FindAsset(manager, CrewMeshPath);
    if (mesh.IsNull()) {
        return rocks::Result<void>::Success();
    }

    for (rocks::usize index = 0; index < sizeof(Roles) / sizeof(Roles[0]); ++index) {
        const Role& role = Roles[index];
        const SkyCarrierCrewSpot& spot = SkyCarrierCrewSpots[index];
        const rocks::AssetId clip = FindAsset(manager, role.clip);
        const rocks::AssetId materials[2] = {FindAsset(manager, role.materials[0]),
                                             FindAsset(manager, role.materials[1])};
        if (clip.IsNull()) {
            continue;
        }

        auto actor = world.SpawnActorDeferred<rocks::SkeletalMeshActor>(
            rocks::SpawnParams::At(Placed(rocks::Vec3d(spot.x, spot.y, 0.0),
                                          rocks::Rotator<double>(0.0, spot.yaw, 0.0), spot.scale)));
        if (!actor) {
            return Fail(actor.Error());
        }

        auto root = RootOf(world, actor.Value());
        if (!root) {
            return Fail(root.Error());
        }

        rocks::Result<void> result = world.With<rocks::SkeletalMeshComponent>(
            root.Value(), [&](rocks::SkeletalMeshComponent& component) noexcept {
                return Dress(component, mesh, clip, materials);
            });
        if (!result) {
            (void)world.DestroyActor(actor.Value());
            return result;
        }

        result = world.FinishSpawning(actor.Value());
        if (result) {
            result = world.With<rocks::SceneComponent>(
                root.Value(), [ship](rocks::SceneComponent& component) noexcept {
                    return component.AttachTo(ship);
                });
        }

        if (result) {
            result =
                world.With<SkyCarrierMotion>(motion, [&root](SkyCarrierMotion& value) noexcept {
                    return value.AddCrew(root.Value());
                });
        }

        // 전투기와 같은 프레임의 시각으로 자세를 구한다.
        if (result) {
            result = world.AddTickPrerequisite({root.Value()}, {motion});
        }

        if (!result) {
            return result;
        }
    }

    return rocks::Result<void>::Success();
}

} // namespace sandbox::sky_carrier
