#include <AnimationRuntime/SharedAnimationClipBinding.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include "SkeletalMeshAnimationSource.h"
#include "SkeletalMeshBlendPlayback.h"
#include "SkeletalMeshGraphPlayback.h"
#include "SkeletalMeshPreviewBase.h"

// 단일 재생에서 애니메이션 블렌드만의 부분이다(Docs/Design/AnimationBlend 6.6절).
namespace rocks {

namespace skeletal_mesh_animation_blend {

constexpr LogCategory LogSkeletalMeshAnimationBlend{"WorldIntegration.SkeletalMeshAnimationBlend"};

bool IsFinite(Vec2 value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y);
}

} // namespace skeletal_mesh_animation_blend

Result<void> SkeletalMeshComponent::SetInitialBlendInput(Vec2 input) noexcept {
    if (!skeletal_mesh_animation_blend::IsFinite(input)) {
        return component_checks::Invalid();
    }

    StoreOnly(startValuesWait_, &SkeletalMeshComponent::AssignInitialBlendInput, input);
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::SetAnimationBlendInput(Vec2 input) noexcept {
    if (!skeletal_mesh_animation_blend::IsFinite(input)) {
        return component_checks::Invalid();
    }

    if (!CanUseSingleNodeApi("SetAnimationBlendInput")) {
        return Result<void>::Success();
    }

    blendInput_ = input;
    if (LoadedAnimationBlend() != nullptr) {
        blendPlayback_->SetInput(input, clipLooping_);
    }

    return Result<void>::Success();
}

Vec2 SkeletalMeshComponent::AnimationBlendInput() const noexcept {
    return blendInput_;
}

Vec2 SkeletalMeshComponent::SmoothedAnimationBlendInput() const noexcept {
    return LoadedAnimationBlend() != nullptr ? blendPlayback_->SmoothedInput() : Vec2();
}

double SkeletalMeshComponent::AnimationBlendLength() const noexcept {
    return LoadedAnimationBlend() != nullptr ? blendPlayback_->Length() : 0.0;
}

const AnimationBlendShared* SkeletalMeshComponent::LoadedAnimationBlend() const noexcept {
    return blendPlayback_ ? blendPlayback_->Data().Get() : nullptr;
}

Optional<float> SkeletalMeshComponent::AnimationLength() const noexcept {
    if (loadedClip_) {
        return loadedClip_->playLength;
    }

    constexpr float BlendLength = 1.0f;
    return LoadedAnimationBlend() != nullptr ? Optional<float>(BlendLength) : Optional<float>();
}

SkeletalMeshAnimationSource SkeletalMeshComponent::AnimationSource() const noexcept {
    if (graphPlayback_ && graphPlayback_->Data()) {
        return graphPlayback_->Source();
    }

    SkeletalMeshAnimationSource source;
    source.asset = currentClip_.asset;
    source.clip = loadedClip_;
    if (blendPlayback_) {
        source.blend = blendPlayback_->Data();
    }

    return source;
}

void SkeletalMeshComponent::RestartBlend() noexcept {
    if (LoadedAnimationBlend() != nullptr) {
        blendPlayback_->Restart(blendInput_, clipTime_, clipLooping_);
    }
}

void SkeletalMeshComponent::ResetBlendClock() noexcept {
    blendLoops_ = 0;
#if ROCKS_WITH_EDITOR_DATA
    if (previewBase_) {
        previewBase_->seconds = 0.0;
    }
#endif
}

bool SkeletalMeshComponent::BindLoadedBlend(const SkinnedMeshShared& mesh) noexcept {
    const AnimationBlendShared& blend = *LoadedAnimationBlend();
    if (!MatchesMeshSkeleton(mesh, blend.skeleton)) {
        return false;
    }

    Array<SharedAnimationClipWarning> warnings(clipLocal_.GetAllocator());
    auto bound = blendPlayback_->Bind(mesh.bones, warnings);
    if (bound) {
        bound = clipCurves_.TryReserve(blendPlayback_->CurveCapacity());
    }

    if (!bound) {
        Log::Warning(skeletal_mesh_animation_blend::LogSkeletalMeshAnimationBlend,
                     "Animation blend {Asset} could not be bound to skinned mesh {Mesh}: {Error}",
                     currentClip_.asset, GetSkinnedAsset().asset, ErrorCodeName(bound.Error()));
        return false;
    }

    for (const SharedAnimationClipWarning& warning : warnings) {
        Log::Warning(skeletal_mesh_animation_blend::LogSkeletalMeshAnimationBlend,
                     "Animation blend {Asset} clip {Clip} binding: {Warning} (bone {Bone})",
                     currentClip_.asset, warning.clip, ClipBindingWarningName(warning.warning.kind),
                     warning.warning.index);
    }

    return true;
}

} // namespace rocks
