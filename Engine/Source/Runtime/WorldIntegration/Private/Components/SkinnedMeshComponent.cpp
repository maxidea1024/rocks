#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkinnedAsset.generated.h>
#include <Meta/GeneratedType.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

namespace rocks {

SkinnedMeshComponent::SkinnedMeshComponent(Allocator& allocator) noexcept
    : MeshComponent(allocator), skinnedAsset_(allocator), skinCacheUsage_(allocator) {
    // UE SkinnedMeshComponent.cpp:480 CanCharacterStepUpOn = ECB_Owner.
    canCharacterStepUpOn_ = rocks::CanBeCharacterBase::Owner;
}

Result<void>
SkinnedMeshComponent::SetSkinnedAsset(const SoftObjectRef<SkinnedAsset>& asset) noexcept {
    if (auto valid = asset.Validate(); !valid) {
        return valid;
    }

    if (skinnedAsset_ == asset) {
        return Result<void>::Success();
    }

    if (auto assigned = skinnedAsset_.TryAssign(asset); !assigned) {
        return assigned;
    }

    MarkRenderStateDirtyIfPresent();
    return Result<void>::Success();
}

rocks::SkinCacheUsage SkinnedMeshComponent::SkinCacheUsageAt(int32 lod) const noexcept {
    if (lod < 0 || static_cast<usize>(lod) >= skinCacheUsage_.Size()) {
        return rocks::SkinCacheUsage::Auto;
    }

    return skinCacheUsage_[static_cast<usize>(lod)];
}

Result<void> SkinnedMeshComponent::SetSkinCacheUsage(int32 lod,
                                                     rocks::SkinCacheUsage usage) noexcept {
    if (lod < 0 || static_cast<uint32>(lod) >= SkeletalMeshMaxLods) {
        return component_checks::Invalid();
    }

    const usize index = static_cast<usize>(lod);
    if (index < skinCacheUsage_.Size()) {
        Change(skinCacheUsage_[index], usage);
        return Result<void>::Success();
    }

    // 늘리기(UE 편집 배열 — 새 원소는 Auto). 할당 실패면 값 그대로다.
    if (auto grown = skinCacheUsage_.TryResize(index + 1); !grown) {
        return grown;
    }

    skinCacheUsage_[index] = usage;
    MarkRenderStateDirtyIfPresent();
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::SetForcedLodModel(int32 model) noexcept {
    if (model < 0) {
        return component_checks::Invalid();
    }

    Change(forcedLodModel_, model);
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::SetMinLodModel(int32 lod) noexcept {
    if (lod < 0) {
        return component_checks::Invalid();
    }

    Change(minLodModel_, lod);
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::SetStreamingDistanceMultiplier(float multiplier) noexcept {
    if (!component_checks::NonNegative(multiplier)) {
        return component_checks::Invalid();
    }

    Change(streamingDistanceMultiplier_, multiplier);
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::SetWorldPositionOffsetDisableDistance(int32 distance) noexcept {
    if (distance < 0) {
        return component_checks::Invalid();
    }

    Change(worldPositionOffsetDisableDistance_, distance);
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::SetNanitePixelProgrammableDistance(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    Change(nanitePixelProgrammableDistance_, distance);
    return Result<void>::Success();
}

Result<void>
SkinnedMeshComponent::SetCapsuleIndirectShadowMinVisibility(float visibility) noexcept {
    if (!component_checks::InRange(visibility, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    Change(capsuleIndirectShadowMinVisibility_, visibility);
    return Result<void>::Success();
}

} // namespace rocks
