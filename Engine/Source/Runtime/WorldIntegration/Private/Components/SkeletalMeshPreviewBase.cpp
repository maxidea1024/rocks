#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshPreviewBase.h"

#include "SkeletalMeshBlendPlayback.h"

#include <Animation/AnimationClip.generated.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlend.h>
#include <AnimationRuntime/Attributes/AnimationAttributeBlendModeTable.h>
#include <AnimationRuntime/Attributes/ClipAttributeEvaluation.h>
#include <AnimationRuntime/ClipBindingWarning.h>
#include <AnimationRuntime/ClipEvaluation.h>
#include <AnimationRuntime/ClipPoseContext.h>
#include <AnimationRuntime/ClipTravel.h>
#include <AnimationRuntime/CurveBlend.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Meta/GeneratedType.h>
#include <World/Component.generated.h>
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

// 가산 블렌드의 미리 보기 바탕이다(Docs/Design/AnimationBlend 10.7절).
namespace rocks {

namespace skeletal_mesh_preview_base {

constexpr LogCategory LogSkeletalMeshPreviewBase{"WorldIntegration.SkeletalMeshPreviewBase"};

} // namespace skeletal_mesh_preview_base

SkeletalMeshPreviewBase::SkeletalMeshPreviewBase(Allocator& allocator) noexcept
    : clip(allocator), binding(allocator), report(allocator), curves(allocator),
      attributes(allocator) {
}

void SkeletalMeshPreviewBase::Advance(double moveSeconds) noexcept {
    constexpr bool Loops = true;
    if (data) {
        seconds = MoveClipTime(seconds, moveSeconds, data->playLength, Loops).endSeconds;
    }
}

void SkeletalMeshPreviewBase::EvaluatePose(const PoseSkeleton& bones, const RequiredBones& required,
                                           Span<Transform3f> local,
                                           Span<Transform3f> component) const noexcept {
    ROCKS_ASSERT(isBound);
    ClipPoseContext context;
    context.seconds = seconds;
    context.interpolation = data->interpolation;
    context.rootMotion = data->rootMotion;
    EvaluateClipPose(bones, binding, data->playback, required, context, local, component);
}

Result<void> SkeletalMeshPreviewBase::AddCurves(CurveSet& inOut) noexcept {
    ROCKS_ASSERT(isBound);
    if (auto evaluated = EvaluateClipCurveSet(data->playback, seconds, curves); !evaluated) {
        return evaluated;
    }

    constexpr float FullWeight = 1.0f;
    if (auto added = AccumulateCurves(curves, inOut, FullWeight); !added) {
        return added;
    }

    return OverrideCurves(inOut, curves);
}

Result<void> SkeletalMeshPreviewBase::AddAttributes(const RequiredBones& required,
                                                    const AnimationAttributeBlendModeTable* modes,
                                                    AnimationAttributeSet& inOut) noexcept {
    ROCKS_ASSERT(isBound);
    if (auto evaluated =
            EvaluateClipAttributes(binding, data->playback, required, seconds, attributes);
        !evaluated) {
        return evaluated;
    }

    if (modes != nullptr) {
        modes->ApplyTo(attributes);
    }

    constexpr float FullWeight = 1.0f;
    if (auto added = AccumulateAdditiveAnimationAttributes(attributes, inOut, FullWeight); !added) {
        return added;
    }

    return inOut.TryAssign(attributes);
}

Result<void>
SkeletalMeshComponent::SetPreviewBaseClip(const SoftObjectRef<AnimationClip>& clip) noexcept {
    if (auto valid = clip.Validate(); !valid) {
        return valid;
    }

    if (clip.IsNull()) {
        if (previewBase_) {
            ReleasePreviewBaseLoad();
            previewBase_.Reset();
            RefreshPreviewBasePose();
        }

        return Result<void>::Success();
    }

    if (!previewBase_) {
        Allocator& allocator = clipLocal_.GetAllocator();
        auto made = UniquePtr<SkeletalMeshPreviewBase>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (auto assigned = made.Value()->clip.TryAssign(clip); !assigned) {
            return assigned;
        }

        previewBase_ = Move(made.Value());
    } else if (!(previewBase_->clip == clip)) {
        if (auto assigned = previewBase_->clip.TryAssign(clip); !assigned) {
            return assigned;
        }
    } else if (PreviewBaseState() != PreviewBaseClipState::Failed) {
        return Result<void>::Success();
    }

    // 등록하기 전이면 등록할 때 요청한다.
    previewBase_->isSettled = false;
    if (HasWorld() && IsRegistered()) {
        RequestPreviewBaseLoad();
    }

    return Result<void>::Success();
}

PreviewBaseClipState SkeletalMeshComponent::PreviewBaseState() const noexcept {
    if (!previewBase_) {
        return PreviewBaseClipState::None;
    }

    if (!previewBase_->isSettled || (previewBase_->data && LoadedSkinnedMesh() == nullptr)) {
        return PreviewBaseClipState::Loading;
    }

    return previewBase_->isBound ? PreviewBaseClipState::Ready : PreviewBaseClipState::Failed;
}

const AnimationClipShared* SkeletalMeshComponent::LoadedPreviewBaseClip() const noexcept {
    return previewBase_ ? previewBase_->data.Get() : nullptr;
}

Result<void> SkeletalMeshComponent::ApplyLoadedPreviewBaseClip(
    AssetId requested, SharedPtr<const AnimationClipShared> shared) noexcept {
    if (!previewBase_ || !shared || requested.IsNull() || previewBase_->clip.asset != requested ||
        previewBase_->clip.objectPath.ByteCount() != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SkeletalMeshPreviewBase& base = *previewBase_;
    base.isSettled = true;
    if (base.data == shared) {
        // 전에 연결하지 못했으면 다시 해 본다.
        if (!base.isBound) {
            BindPreviewBase();
            RefreshPreviewBasePose();
        }

        return Result<void>::Success();
    }

    // 같은 클립의 새 판이면 시간을 이어 간다.
    base.seconds = base.dataAsset == requested
                       ? math::Clamp(base.seconds, 0.0, static_cast<double>(shared->playLength))
                       : 0.0;
    base.data = Move(shared);
    base.dataAsset = requested;
    BindPreviewBase();
    RefreshPreviewBasePose();
    return Result<void>::Success();
}

void SkeletalMeshComponent::RequestPreviewBaseLoad() noexcept {
    if (!previewBase_) {
        return;
    }

    previewBase_->isSettled = false;
    const AssetId asset = previewBase_->clip.asset;
    if (previewBase_->clip.objectPath.ByteCount() != 0) {
        Log::Warning(skeletal_mesh_preview_base::LogSkeletalMeshPreviewBase,
                     "Preview base clip {Asset} is not loaded: sub-object paths are not supported",
                     asset);
        ReleasePreviewBaseLoad();
        FailPreviewBaseLoad();
        return;
    }

    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        Log::Warning(skeletal_mesh_preview_base::LogSkeletalMeshPreviewBase,
                     "Preview base clip {Asset} is not loaded: the world has no "
                     "ComponentAssetLoader bound to an AssetManager",
                     asset);
        FailPreviewBaseLoad();
        return;
    }

    auto requested = loader->Request(Handle(), ComponentPreviewBaseClipAssetSlot, asset,
                                     GeneratedType<AnimationClip>::Id(), &OnClipReady);
    if (!requested) {
        Log::Warning(skeletal_mesh_preview_base::LogSkeletalMeshPreviewBase,
                     "Preview base clip {Asset} could not be requested: {Error}", asset,
                     ErrorCodeName(requested.Error()));
        FailPreviewBaseLoad();
    }
}

void SkeletalMeshComponent::ReleasePreviewBaseLoad() noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!previewBase_ || !HasWorld()) {
        return;
    }

    previewBase_->isSettled = false;
    if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), ComponentPreviewBaseClipAssetSlot);
    }
}

void SkeletalMeshComponent::FailPreviewBaseLoad() noexcept {
    if (!previewBase_) {
        return;
    }

    previewBase_->isSettled = true;
    previewBase_->isBound = false;
    previewBase_->data.Reset();
    previewBase_->dataAsset = AssetId{};
    RefreshPreviewBasePose();
}

void SkeletalMeshComponent::BindPreviewBase() noexcept {
    if (!previewBase_) {
        return;
    }

    SkeletalMeshPreviewBase& base = *previewBase_;
    base.isBound = false;
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (mesh == nullptr || !base.data) {
        return;
    }

    const AnimationClipShared& clip = *base.data;
    if (clip.additiveType != AdditiveType::None) {
        Log::Warning(skeletal_mesh_preview_base::LogSkeletalMeshPreviewBase,
                     "Preview base clip {Asset} is additive; the reference pose is used instead",
                     base.dataAsset);
        return;
    }

    if (clip.skeleton.IsNull() || clip.skeleton != mesh->skeleton) {
        Log::Warning(skeletal_mesh_preview_base::LogSkeletalMeshPreviewBase,
                     "Preview base clip {Asset} skeleton does not match skinned mesh {Mesh} "
                     "skeleton; the reference pose is used instead",
                     base.dataAsset, GetSkinnedAsset().asset);
        return;
    }

    auto built =
        BuildClipBinding(mesh->bones, clip.skeletonReference.View(), clip.retargetSources.View(),
                         clip.playback, clip.retargetSource, base.binding, base.report);
    if (!built) {
        Log::Warning(skeletal_mesh_preview_base::LogSkeletalMeshPreviewBase,
                     "Preview base clip {Asset} could not be bound to skinned mesh {Mesh}: {Error}",
                     base.dataAsset, GetSkinnedAsset().asset, ErrorCodeName(built.Error()));
        return;
    }

    for (const ClipBindingWarning& warning : base.report.warnings) {
        Log::Warning(skeletal_mesh_preview_base::LogSkeletalMeshPreviewBase,
                     "Preview base clip {Asset} binding: {Warning} (bone {Bone})", base.dataAsset,
                     ClipBindingWarningName(warning.kind), warning.index);
    }

    base.isBound = true;
}

bool SkeletalMeshComponent::ShowsPreviewBase() const noexcept {
    return previewBase_ && previewBase_->isBound && blendPlayback_ && blendPlayback_->IsAdditive();
}

void SkeletalMeshComponent::RefreshPreviewBasePose() noexcept {
    // 시간을 진행하는 중이면 그 뒤의 평가가 새 바탕을 읽는다.
    if (hasClipBinding_ && blendPlayback_ && blendPlayback_->IsAdditive() && CanAnimate() &&
        !isAnimationBusy_) {
        RefreshBoneTransforms();
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
