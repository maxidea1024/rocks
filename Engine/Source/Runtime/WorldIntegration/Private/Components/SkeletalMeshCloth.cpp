#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include "SkeletalMeshClothSettings.h"

// SkeletalMeshComponent 천 판정이다(Docs/Design/ClothSimulation 13.3.1절·13.3.3절·13.3.9절 —
// CX7b1b1): 천 칸 setter, 천 쓰임·진행 조건, 천 시작 항목 선언·등록·해제. 인스턴스·진행·되돌림은
// CX7b1b2다.
namespace rocks {

namespace {

constexpr LogCategory LogSkeletalMeshCloth{"WorldIntegration.SkeletalMeshCloth"};

} // namespace

Result<void> SkeletalMeshComponent::SetClothVelocityScale(float scale) noexcept {
    if (!component_checks::InRange(scale, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    Change(clothVelocityScale_, scale);
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetClothBlendWeight(float weight) noexcept {
    if (!math::IsFinite(weight)) {
        return component_checks::Invalid();
    }

    Change(clothBlendWeight_, weight);
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetClothMaxDistanceScale(float scale) noexcept {
    if (!component_checks::InRange(scale, 0.0f, MaxClothScale)) {
        return component_checks::Invalid();
    }

    clothMaxDistanceScale_ = scale;
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetClothGeometryScale(float scale) noexcept {
    if (!component_checks::InRange(scale, 0.0f, MaxClothScale)) {
        return component_checks::Invalid();
    }

    Change(clothGeometryScale_, scale);
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetTeleportDistanceThreshold(float threshold) noexcept {
    if (!math::IsFinite(threshold)) {
        return component_checks::Invalid();
    }

    Change(teleportDistanceThreshold_, threshold);
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetTeleportRotationThreshold(float threshold) noexcept {
    if (!math::IsFinite(threshold)) {
        return component_checks::Invalid();
    }

    Change(teleportRotationThreshold_, threshold);
    return Result<void>::Success();
}

bool SkeletalMeshComponent::HasActiveClothing() const noexcept {
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (mesh == nullptr) {
        return false;
    }

    for (const SkinnedMeshLodInfo& lod : mesh->lods) {
        if (!lod.clothDataIndices.IsEmpty()) {
            return true;
        }
    }

    return false;
}

bool SkeletalMeshComponent::HasActiveClothingForLod(int32 lod) const noexcept {
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    return mesh != nullptr && lod >= 0 && static_cast<usize>(lod) < mesh->lods.Size() &&
           !mesh->lods[static_cast<usize>(lod)].clothDataIndices.IsEmpty();
}

bool SkeletalMeshComponent::CanSimulateClothing() const noexcept {
    // UE CanSimulateClothing(SMC:868–889). 전용 서버 판정은 World 네트워크 모드 때(1.3절).
    if (LoadedSkinnedMesh() == nullptr || !allowClothActors_ ||
        !skeletal_mesh_cloth_settings::ClothEnabledVar.Get()) {
        return false;
    }

    const int32 threshold = skeletal_mesh_cloth_settings::LodThresholdVar.Get();
    const int32 lod = PredictedLod();
    if (threshold >= 0 && (lod < 0 || lod > threshold)) {
        return false;
    }

    return HasActiveClothing();
}

bool SkeletalMeshComponent::ShouldRunClothTick() const noexcept {
    // UE ShouldRunClothTick(SMC:848–866).
    return !clothingSimulationSuspended_ && CanSimulateClothing() &&
           HasActiveClothingForLod(PredictedLod());
}

Mat4d SkeletalMeshComponent::RootBoneWorldMatrix() const noexcept {
    const Mat4d world = WorldMatrix();
    const Span<const Transform3f> bones = ComponentSpaceTransforms();
    return bones.IsEmpty() ? world : bones[0].ToTransform3d().ToMatrix() * world;
}

void SkeletalMeshComponent::RegisterClothTickPrerequisite() noexcept {
    if (!HasWorld()) {
        return;
    }

    const TickPoint cloth{Handle(), TickFunctionHook(ClothStartTickFunction)};
    const TickPoint primary{Handle(), TickHook::Update};
    if (auto added = GetWorld().AddTickPrerequisite(cloth, primary); !added) {
        Log::Warning(LogSkeletalMeshCloth,
                     "Skeletal mesh component #{Slot} could not order its cloth tick after its "
                     "primary tick: {Error}",
                     Handle().slot, ErrorCodeName(added.Error()));
    }
}

void SkeletalMeshComponent::UpdateClothTickRegistration() noexcept {
    if (!HasWorld()) {
        return;
    }

    World& world = GetWorld();
    const bool wanted = IsTickEnabled() && ShouldRunClothTick();
    const bool registered = world.IsTickFunctionRegistered(Handle(), ClothStartTickFunction);
    if (wanted == registered) {
        return;
    }

    if (!wanted) {
        (void)world.UnregisterTickFunction(Handle(), ClothStartTickFunction);
        return;
    }

    // 설정은 주 Tick을 따른다(UE SetupActorComponentTickFunction — ActorComponent.cpp:1739–1753).
    TickFunctionSettings settings;
    settings.phase = TickPhase::PrePhysics;
    settings.priority = PrimaryTick().priority;
    settings.intervalSeconds = PrimaryTick().intervalSeconds;
    settings.tickWhenPaused = PrimaryTick().tickWhenPaused;
    auto added = world.RegisterTickFunction(Handle(), ClothStartTickFunction, settings);
    // 시작 전이면 NotReady다(OnRegisterTickFunctions가 다시 판정한다).
    if (!added && added.Error() != ErrorCode::NotReady) {
        Log::Warning(LogSkeletalMeshCloth,
                     "Skeletal mesh component #{Slot} could not register its cloth tick: {Error}",
                     Handle().slot, ErrorCodeName(added.Error()));
    }
}

void SkeletalMeshComponent::OnRegisterTickFunctions() noexcept {
    SkinnedMeshComponent::OnRegisterTickFunctions();
    UpdateClothTickRegistration();
}

void SkeletalMeshComponent::OnTickEnabledChanged(bool enabled) noexcept {
    SkinnedMeshComponent::OnTickEnabledChanged(enabled);
    if (!enabled && HasWorld() &&
        GetWorld().IsTickFunctionRegistered(Handle(), ClothStartTickFunction)) {
        (void)GetWorld().UnregisterTickFunction(Handle(), ClothStartTickFunction);
    }
}

void SkeletalMeshComponent::OnTickFunction(uint8 function, const TickContext& context) noexcept {
    SkinnedMeshComponent::OnTickFunction(function, context);
    // 천 진행·되돌림은 CX7b1b2다(13.3.7절).
}

} // namespace rocks
