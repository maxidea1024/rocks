#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshDebugPose.h"

#include "SkeletalMeshAnimationCompositions.h"

#include <Animation/AnimationClip.generated.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <World/Component.generated.h>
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
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

// 다른 캐릭터의 자세를 그대로 보인다(Docs/Design/AnimationGraph 26.6절).
namespace rocks {

namespace skeletal_mesh_debug_pose {

// lod의 morph target 수다. 렌더 몫이 없는 메시는 0이다. 없는 LOD면 거짓이다.
bool HasMorphCount(const SkinnedMeshShared& mesh, int32 lod, usize count) noexcept {
    if (lod < 0) {
        return false;
    }

    const usize index = static_cast<usize>(lod);
    if (mesh.lods.IsEmpty()) {
        return index == 0 && count == 0;
    }

    return index < mesh.lods.Size() && mesh.lods[index].morphTargets.Size() == count;
}

} // namespace skeletal_mesh_debug_pose

Result<void> SkeletalMeshComponent::DebugShowPose(AssetId mesh, int32 lod,
                                                  Span<const Transform3f> pose,
                                                  Span<const float> morphs) noexcept {
    if (!LeaderPoseComponent().IsNull()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (IsAdvancingAnimation()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const SkinnedMeshShared* const shared = LoadedSkinnedMesh();
    const Span<Transform3f> component = MutableComponentSpace();
    if (shared == nullptr || GetSkinnedAsset().asset != mesh || pose.Size() != component.Size() ||
        !skeletal_mesh_debug_pose::HasMorphCount(*shared, lod, morphs.Size())) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 자료를 모두 마련한 뒤에 바꾼다.
    Allocator& allocator = clipLocal_.GetAllocator();
    Array<float> weights(allocator);
    if (auto copied = weights.TryAppend(morphs); !copied) {
        return copied;
    }

    if (!debugPose_) {
        auto made = UniquePtr<SkeletalMeshDebugPose>::TryMake(allocator, allocator);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        debugPose_ = Move(made.Value());
        // 돌아왔을 때 앞의 관성 블렌드가 받은 자세에서 잇지 않게 한다.
        ForgetInertialPoseHistory();
    }

    debugPose_->morphs = Move(weights);
    debugPose_->lod = lod;
    for (usize bone = 0; bone < pose.Size(); ++bone) {
        component[bone] = pose[bone];
    }

    clipLocalShown_ = false;
    poseBlended_ = false;
    OnPoseWritten();
    return Result<void>::Success();
}

void SkeletalMeshComponent::DebugStopShowingPose() noexcept {
    if (!debugPose_) {
        return;
    }

    debugPose_.Reset();
    // 재생은 지금 LOD의 본만 쓰므로 나머지에 받은 자세가 남지 않게 한다. 재생하는 것이 없으면
    // 참조 자세다.
    const SkinnedMeshShared* const shared = LoadedSkinnedMesh();
    const Span<Transform3f> component = MutableComponentSpace();
    if (shared == nullptr || component.Size() != shared->bones.BoneCount()) {
        return;
    }

    const Span<const Transform3f> reference = shared->bones.ReferenceComponent();
    for (usize bone = 0; bone < component.Size(); ++bone) {
        component[bone] = reference[bone];
    }

    OnPoseWritten();
    // 시간을 진행하는 중이면 그 뒤의 평가가 채운다.
    if (CanAnimate() && !IsAdvancingAnimation()) {
        EvaluateAnimationPose();
    }

    RefreshMorphTargets();
}

void SkeletalMeshComponent::WriteDebugMorphs(const SkinnedMeshShared& mesh,
                                             Span<const SkinnedMorphTarget> targets,
                                             Span<float> weights) const noexcept {
    const usize lod = static_cast<usize>(debugPose_->lod);
    // 받은 뒤에 메시가 바뀌었다. 다음에 받을 때까지 0이다.
    if (lod >= mesh.lods.Size() ||
        mesh.lods[lod].morphTargets.Size() != debugPose_->morphs.Size()) {
        return;
    }

    const Span<const SkinnedMorphTarget> sources = mesh.lods[lod].morphTargets.View();
    for (usize source = 0; source < sources.Size(); ++source) {
        if (debugPose_->morphs[source] == 0.0f || sources[source].name.IsNone()) {
            continue;
        }

        // 같은 LOD면 차례가 같다.
        if (source < targets.Size() && targets[source].name == sources[source].name) {
            weights[source] = debugPose_->morphs[source];
            continue;
        }

        for (usize target = 0; target < targets.Size(); ++target) {
            if (targets[target].name == sources[source].name) {
                weights[target] = debugPose_->morphs[source];
                break;
            }
        }
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
