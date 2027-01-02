#include <Animation/AnimationClip.generated.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationCompositionChange.generated.h>
#include <WorldIntegration/Components/AnimationCompositionChange.h>
#include <WorldIntegration/Components/AnimationCompositionChangeKind.generated.h>
#include <WorldIntegration/Components/AnimationCompositionNotStartedReason.generated.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/ClipEventPhase.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshClipEvent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include "SkeletalMeshAnimationCompositions.h"

// SkeletalMeshComponent의 컴포지션 재생 함수다(Docs/Design/AnimationComposition 6.1절). 실제 일은
// SkeletalMeshAnimationCompositions가 한다.
namespace rocks {

namespace skeletal_mesh_component_compositions {

// reference가 대표 에셋 하나를 가리키는지 본다. 하위 객체 경로는 로드할 수 없다(EngineRuntime
// 33.6절).
template <class T>
Result<AssetId> ReadPlayedAsset(const SoftObjectRef<T>& reference) noexcept {
    if (auto valid = reference.Validate(); !valid) {
        return Result<AssetId>::Failure(valid.Error());
    }

    if (reference.asset.IsNull()) {
        return Result<AssetId>::Failure(ErrorCode::InvalidArgument);
    }

    return reference.objectPath.ByteCount() == 0 ? Result<AssetId>::Success(reference.asset)
                                                 : Result<AssetId>::Failure(ErrorCode::Unsupported);
}

} // namespace skeletal_mesh_component_compositions

Result<void> SkeletalMeshComponent::EnsureAnimationCompositions() noexcept {
    if (animationCompositions_) {
        return Result<void>::Success();
    }

    Allocator& allocator = clipLocal_.GetAllocator();
    auto made = UniquePtr<SkeletalMeshAnimationCompositions>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    animationCompositions_ = Move(made.Value());
    return Result<void>::Success();
}

Result<AnimationCompositionHandle> SkeletalMeshComponent::PlayAnimationComposition(
    const SoftObjectRef<AnimationComposition>& composition,
    const AnimationCompositionPlayOptions& options) noexcept {
    using PlayResult = Result<AnimationCompositionHandle>;
    auto asset = skeletal_mesh_component_compositions::ReadPlayedAsset(composition);
    if (!asset) {
        return PlayResult::Failure(asset.Error());
    }

    if (auto ensured = EnsureAnimationCompositions(); !ensured) {
        return PlayResult::Failure(ensured.Error());
    }

    return animationCompositions_->Play(*this, asset.Value(), options);
}

Result<void> SkeletalMeshComponent::PreloadAnimationComposition(
    const SoftObjectRef<AnimationComposition>& composition) noexcept {
    auto asset = skeletal_mesh_component_compositions::ReadPlayedAsset(composition);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    if (auto ensured = EnsureAnimationCompositions(); !ensured) {
        return ensured;
    }

    return animationCompositions_->Preload(*this, asset.Value());
}

Result<AnimationCompositionHandle>
SkeletalMeshComponent::PlayClipInSlot(const SoftObjectRef<AnimationClip>& clip, Name slot,
                                      const ClipInSlotOptions& options) noexcept {
    using PlayResult = Result<AnimationCompositionHandle>;
    auto asset = skeletal_mesh_component_compositions::ReadPlayedAsset(clip);
    if (!asset) {
        return PlayResult::Failure(asset.Error());
    }

    if (auto ensured = EnsureAnimationCompositions(); !ensured) {
        return PlayResult::Failure(ensured.Error());
    }

    return animationCompositions_->PlayClip(*this, asset.Value(), slot, options);
}

Result<void>
SkeletalMeshComponent::PreloadSlotClip(const SoftObjectRef<AnimationClip>& clip) noexcept {
    auto asset = skeletal_mesh_component_compositions::ReadPlayedAsset(clip);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    if (auto ensured = EnsureAnimationCompositions(); !ensured) {
        return ensured;
    }

    return animationCompositions_->PreloadClip(*this, asset.Value());
}

Result<void> SkeletalMeshComponent::ApplyLoadedSlotClip(
    AssetId clip, SharedPtr<const AnimationSlotClipShared> shared) noexcept {
    if (clip.IsNull() || !shared || shared->clips.IsEmpty() || !shared->clips[0].data) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsRegistered()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto ensured = EnsureAnimationCompositions(); !ensured) {
        return ensured;
    }

    return animationCompositions_->ApplyLoadedClip(*this, clip, Move(shared));
}

Result<void> SkeletalMeshComponent::ApplyLoadedAnimationComposition(
    AssetId composition, SharedPtr<const AnimationCompositionShared> shared) noexcept {
    if (composition.IsNull() || !shared) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsRegistered()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto ensured = EnsureAnimationCompositions(); !ensured) {
        return ensured;
    }

    return animationCompositions_->ApplyLoaded(*this, composition, Move(shared));
}

Result<void> SkeletalMeshComponent::StopAnimationComposition(
    AnimationCompositionHandle handle,
    const Optional<AnimationCompositionBlendOverride>& blendOut) noexcept {
    return animationCompositions_ ? animationCompositions_->Stop(*this, handle, blendOut)
                                  : Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<void> SkeletalMeshComponent::StopAnimationCompositionsInGroup(
    Name slotGroup, const Optional<AnimationCompositionBlendOverride>& blendOut) noexcept {
    return animationCompositions_ ? animationCompositions_->StopGroup(*this, slotGroup, blendOut)
                                  : Result<void>::Success();
}

Result<void> SkeletalMeshComponent::StopAllAnimationCompositions(
    const Optional<AnimationCompositionBlendOverride>& blendOut) noexcept {
    return animationCompositions_ ? animationCompositions_->StopAll(*this, blendOut)
                                  : Result<void>::Success();
}

Result<void>
SkeletalMeshComponent::JumpToAnimationCompositionSection(AnimationCompositionHandle handle,
                                                         Name section) noexcept {
    return animationCompositions_ ? animationCompositions_->JumpToSection(*this, handle, section)
                                  : Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<void>
SkeletalMeshComponent::SetNextAnimationCompositionSection(AnimationCompositionHandle handle,
                                                          Name section, Name next) noexcept {
    return animationCompositions_
               ? animationCompositions_->SetNextSection(*this, handle, section, next)
               : Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<void>
SkeletalMeshComponent::SetAnimationCompositionPosition(AnimationCompositionHandle handle,
                                                       float seconds, bool fireEvents) noexcept {
    return animationCompositions_
               ? animationCompositions_->SetPosition(*this, handle, seconds, fireEvents)
               : Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<void>
SkeletalMeshComponent::SetAnimationCompositionPlayRate(AnimationCompositionHandle handle,
                                                       float rate) noexcept {
    return animationCompositions_ ? animationCompositions_->SetPlayRate(*this, handle, rate)
                                  : Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<void> SkeletalMeshComponent::SetAnimationCompositionPaused(AnimationCompositionHandle handle,
                                                                  bool paused) noexcept {
    return animationCompositions_ ? animationCompositions_->SetPaused(*this, handle, paused)
                                  : Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<void>
SkeletalMeshComponent::FollowAnimationComposition(AnimationCompositionHandle handle,
                                                  ObjectHandle leaderMesh,
                                                  AnimationCompositionHandle leader) noexcept {
    return animationCompositions_
               ? animationCompositions_->Follow(*this, handle, leaderMesh, leader)
               : Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<void> SkeletalMeshComponent::StopFollowingAnimationComposition(
    AnimationCompositionHandle handle) noexcept {
    return animationCompositions_ ? animationCompositions_->StopFollowing(*this, handle)
                                  : Result<void>::Failure(ErrorCode::StaleHandle);
}

Optional<AnimationCompositionStatus>
SkeletalMeshComponent::FindAnimationComposition(AnimationCompositionHandle handle) const noexcept {
    if (!animationCompositions_) {
        return NullOpt;
    }

    return animationCompositions_->Find(handle);
}

Result<void> SkeletalMeshComponent::CopyAnimationCompositionLinkOverrides(
    AnimationCompositionHandle handle, Array<AnimationCompositionLink>& out) const noexcept {
    return animationCompositions_ ? animationCompositions_->CopyLinkOverrides(handle, out)
                                  : Result<void>::Failure(ErrorCode::StaleHandle);
}

Result<SharedPtr<const AnimationCompositionShared>>
SkeletalMeshComponent::LoadedAnimationComposition(AssetId composition) const noexcept {
    return animationCompositions_
               ? animationCompositions_->Loaded(composition)
               : Result<SharedPtr<const AnimationCompositionShared>>::Failure(ErrorCode::NotFound);
}

Optional<AnimationCompositionPlaySource> SkeletalMeshComponent::FindAnimationCompositionSource(
    AnimationCompositionHandle handle) const noexcept {
    return animationCompositions_ ? animationCompositions_->Player().FindSource(handle)
                                  : Optional<AnimationCompositionPlaySource>();
}

AnimationCompositionHandle
SkeletalMeshComponent::ActiveAnimationComposition(Name slotGroup) const noexcept {
    return animationCompositions_ ? animationCompositions_->Active(slotGroup)
                                  : AnimationCompositionHandle{};
}

Result<void> SkeletalMeshComponent::SetSlotLayers(Span<const AnimationSlotLayer> layers) noexcept {
    Array<AnimationSlotLayer> copy(slotLayers_.GetAllocator());
    if (auto reserved = copy.TryReserve(layers.Size()); !reserved) {
        return reserved;
    }

    for (const AnimationSlotLayer& layer : layers) {
        if (layer.slot.IsNone()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const BranchFilter& branch : layer.branches) {
            if (branch.boneName.IsNone()) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        AnimationSlotLayer value(slotLayers_.GetAllocator());
        if (auto copied = value.TryCopyFrom(layer); !copied) {
            return copied;
        }

        (void)copy.TryPushBack(Move(value));
    }

    return AssignSlotLayers(copy);
}

void SkeletalMeshComponent::OnSlotLayersAssigned() noexcept {
    if (animationCompositions_) {
        animationCompositions_->OnSlotLayersChanged();
    }
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> SkeletalMeshComponent::SetPreviewSlot(Name slot) noexcept {
    const Name current = previewSlotLayers_.IsEmpty() ? Name{} : previewSlotLayers_[0].slot;
    if (slot == current) {
        return Result<void>::Success();
    }

    if (slot.IsNone()) {
        previewSlotLayers_.Clear();
    } else if (previewSlotLayers_.IsEmpty()) {
        AnimationSlotLayer layer(previewSlotLayers_.GetAllocator());
        layer.slot = slot;
        if (auto added = previewSlotLayers_.TryPushBack(Move(layer)); !added) {
            return added;
        }
    } else {
        previewSlotLayers_[0].slot = slot;
    }

    OnSlotLayersAssigned();
    return Result<void>::Success();
}
#endif

void SkeletalMeshComponent::OnSkinnedMeshSettled() noexcept {
    // 같은 자료로 다시 시작하는 그래프의 구간 이벤트가 앞의 것과 이어지지 않게 먼저 끝낸다.
    EndStoppedGraphEvents();
    if (animationCompositions_) {
        animationCompositions_->OnMeshSettled(*this);
    }

    StartAnimationGraph();
    EndStoppedPostProcessEvents();
    ReportUnusedPostProcessParameters();
    RefreshPostProcess();
}

void SkeletalMeshComponent::OnSkinnedMeshLoadFailed() noexcept {
    if (animationCompositions_) {
        animationCompositions_->OnMeshLoadFailed(*this);
    }
}

} // namespace rocks
