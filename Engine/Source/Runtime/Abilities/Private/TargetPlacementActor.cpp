#include "PlacementPreview.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/TargetPlacementActor.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

TargetPlacementActor::TargetPlacementActor(Allocator& allocator) noexcept
    : TargetGroundActor(allocator), previewMaterial(allocator), blockedMaterial(allocator) {
}

TargetPlacementActor::~TargetPlacementActor() noexcept {
}

Result<void> TargetPlacementActor::CheckSettings() const noexcept {
    if (!placedRotation.IsFinite() || (previewMaterial.IsNull() && !blockedMaterial.IsNull())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (const auto found = placedClass.Resolve(GetWorld().Objects().Types()); !found) {
        return Result<void>::Failure(found.Error());
    }

    return TargetGroundActor::CheckSettings();
}

void TargetPlacementActor::OnStartTargeting() noexcept {
    TargetGroundActor::OnStartTargeting();
    World& world = GetWorld();
    const auto made = detail::SpawnPlacementPreview(world, placedClass.Id(), Handle());
    if (!made) {
        Log::Error(LogAbilities,
                   "The placement preview of actor {Avatar} could not be made: {Error}",
                   world.GetEntityId(Avatar()), ErrorCodeName(made.Error()));
        return;
    }

    preview_ = made.Value();
    paintReported_ = false;
}

void TargetPlacementActor::OnStopTargeting() noexcept {
    if (!preview_.IsNull()) {
        (void)GetWorld().DestroyActor(preview_);
        preview_ = {};
    }

    TargetGroundActor::OnStopTargeting();
}

void TargetPlacementActor::OnAim() noexcept {
    TargetGroundActor::OnAim();
    if (preview_.IsNull()) {
        return;
    }

    World& world = GetWorld();
    const auto root = world.With<Actor>(
        preview_, [](const Actor& preview) noexcept { return preview.RootComponent(); });
    (void)world.With<SceneComponent>(
        root ? root.Value() : ObjectHandle{}, [&](SceneComponent& scene) noexcept {
            return scene.SetWorldLocationAndRotation(AimLocation(), placedRotation.ToQuaternion());
        });
    if (!previewMaterial.IsNull()) {
        const bool blocked = !blockedMaterial.IsNull() && !CanConfirm();
        const SoftObjectRef<Object>& material = blocked ? blockedMaterial : previewMaterial;
        const auto painted = detail::PaintPlacementPreview(world, preview_, material);
        if (!painted && !paintReported_) {
            paintReported_ = true;
            Log::Warning(LogAbilities,
                         "A placement preview could not use material {Material}: {Error}",
                         material.asset, ErrorCodeName(painted.Error()));
        }
    }
}

} // namespace rocks
