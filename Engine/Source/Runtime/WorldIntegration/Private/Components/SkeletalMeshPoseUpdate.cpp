#include "PoseUpdateRate.h"
#include "SkeletalMeshShownPose.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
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
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include "SkeletalMeshAnimationCompositions.h"
#include "SkeletalMeshBlendPlayback.h"
#include "SkeletalMeshDebugPose.h"
#include "SkeletalMeshGivenPose.h"
#include "SkeletalMeshGraphPlayback.h"
#include "SkeletalMeshPostProcess.h"
#include "SkeletalMeshPreviewBase.h"
#include "SkeletalMeshPreviewPose.h"

// Tick마다 pose를 계산할지, 보간할지, 그대로 둘지다(Docs/Design/AnimationBudget 2.4절).
namespace rocks {

namespace skeletal_mesh_pose_update {

constexpr LogCategory LogSkeletalMeshPoseUpdate{"WorldIntegration.SkeletalMeshPoseUpdate"};

} // namespace skeletal_mesh_pose_update

void SkeletalMeshComponent::SetPoseUpdateStep(const PoseUpdateStep& step) noexcept {
    ROCKS_ASSERT(step.IsValid());
    nextPoseStep_ = step;
    hasNextPoseStep_ = true;
}

void SkeletalMeshComponent::BeginPoseStep(double deltaSeconds) noexcept {
    const bool usesRate = UsesPoseUpdateRate();
    isPoseStepFromRate_ = usesRate && !hasNextPoseStep_ && !ShouldBlendPhysicsBones();
    if (usesRate && !hasNextPoseStep_) {
        poseStep_ = AdvancePoseUpdateRate(deltaSeconds);
    } else {
        poseStep_ = nextPoseStep_;
    }

    if (!usesRate) {
        StopTakingRenderedViews();
    }

    nextPoseStep_ = PoseUpdateStep{};
    hasNextPoseStep_ = false;
    // 섞기의 입력은 매 프레임 새로 계산한다.
    if (ShouldBlendPhysicsBones()) {
        poseStep_ = PoseUpdateStep{};
    }
}

bool SkeletalMeshComponent::UpdatePose(bool wantsPose) noexcept {
    keepsBodyPose_ = false;
    if (!wantsPose) {
        // 다시 계산할 때는 오래된 pose에서 이어 가지 않는다.
        needsFreshPose_ = true;
        // 건너뛴 Tick에 필요했던 계산은 그 뒤에 재생이 끝났어도 한다.
        if (!posePending_ || !poseStep_.evaluatesPose) {
            return false;
        }
    }

    // UE ShouldUpdateTransform(:1880): 뼈대 갱신 건너뜀이면 평가하지 않는다. 끈 애니메이션도 내장
    // 애니메이션을 돌리지 않는다(외부 체계가 pose를 쓴다 — 38.9절). 단일 클립이 없어도 그래프나
    // 컴포지션을 재생했으면 평가한다. 마지막 재생이 끝나면 참조 pose로 돌아간다. 즉시 이벤트
    // 처리기가 leader pose를 걸었으면 그 pose를 덮어쓰지 않는다. 일시정지면 지금 시간으로
    // 평가한다. 받은 pose는 시간과 상관없다.
    if (!CanAnimate() || !(singleNodeActive_ || animationCompositions_ || graphPlayback_ ||
                           postProcess_ || givenPose_ || HasPreviewPose())) {
        posePending_ = false;
        return poseStep_.evaluatesPose;
    }

    const bool isFresh = NeedsFreshPose();
    if (!isFresh && !poseStep_.evaluatesPose) {
        posePending_ = true;
        return MoveShownPose();
    }

    posePending_ = false;
    const bool interpolates =
        !isFresh && poseStep_.mode == PoseUpdateMode::Interpolate && KeepShownPose();
    if (!interpolates) {
        CatchUpShownPose();
    }

    const bool isComputed = ComputeAnimationPose();
    if (isComputed && interpolates && skipKinematicUpdateWhenInterpolating_) {
        PoseBodiesAsComputed();
        keepsBodyPose_ = true;
    }

    // 계산하는 동안 처리기는 돌지 않는다. 뒤의 이벤트가 pose를 다시 계산하면 그때 켜진다.
    needsFreshPose_ = false;
    if (isComputed) {
        if (interpolates) {
            BlendShownPose();
        }

        ShowAnimationPose();
    }

    if (poseStep_.mode == PoseUpdateMode::Hold) {
        DiscardPoseMotion();
    }

    return true;
}

bool SkeletalMeshComponent::NeedsFreshPose() const noexcept {
    if (needsFreshPose_) {
        return true;
    }

    // 재생하는 것이 없으면 참조 pose로 돌아갈 뿐이라 서두르지 않는다.
    return clipLocalShown_ ? !HasCurrentRequiredBones() : NeedsPoseEvaluation() && !forceRefPose_;
}

bool SkeletalMeshComponent::KeepShownPose() noexcept {
    // 재생하던 것이 없으면 이을 pose도 없다.
    if (!clipLocalShown_) {
        return false;
    }

    if (!shownPose_) {
        Allocator& allocator = clipLocal_.GetAllocator();
        auto made = UniquePtr<SkeletalMeshShownPose>::TryMake(allocator, allocator);
        if (!made) {
            WarnPoseNotInterpolated(made.Error());
            return false;
        }

        shownPose_ = Move(made.Value());
    }

    if (auto kept = shownPose_->Keep(clipLocal_.View(), clipChannels_); !kept) {
        WarnPoseNotInterpolated(kept.Error());
        return false;
    }

    return true;
}

void SkeletalMeshComponent::CatchUpShownPose() noexcept {
    if (shownPose_) {
        shownPose_->CatchUp();
    }
}

void SkeletalMeshComponent::BlendShownPose() noexcept {
    if (auto moved = shownPose_->MoveToward(clipRequired_, clipLocal_.View(), clipChannels_,
                                            poseStep_.blend);
        !moved) {
        WarnPoseNotInterpolated(moved.Error());
    }
}

void SkeletalMeshComponent::PoseBodiesAsComputed() noexcept {
    if (bodies_.IsEmpty()) {
        return;
    }

    // component 공간은 곧 보이는 pose로 다시 채운다.
    FillComponentSpace(LoadedSkinnedMesh()->bones, clipLocal_.View(), clipRequired_.Component(),
                       MutableComponentSpace());
    MoveBodiesToPose();
}

bool SkeletalMeshComponent::MoveShownPose() noexcept {
    if (poseStep_.mode != PoseUpdateMode::Interpolate || !ShowsEarlierPose()) {
        return false;
    }

    BlendShownPose();
    ShowAnimationPose();
    keepsBodyPose_ = skipKinematicUpdateWhenInterpolating_;
    return true;
}

bool SkeletalMeshComponent::ShowsEarlierPose() const noexcept {
    return clipLocalShown_ && shownPose_ && shownPose_->IsBehind();
}

Span<Transform3f> SkeletalMeshComponent::ShownLocalPose() noexcept {
    return ShowsEarlierPose() ? shownPose_->Local() : clipLocal_.View();
}

Span<const Transform3f> SkeletalMeshComponent::ShownLocalPose() const noexcept {
    const SkeletalMeshShownPose* const shown = shownPose_.Get();
    return ShowsEarlierPose() ? shown->Local() : clipLocal_.View();
}

const PoseChannels& SkeletalMeshComponent::ShownChannels() const noexcept {
    return ShowsEarlierPose() ? shownPose_->Channels() : clipChannels_;
}

void SkeletalMeshComponent::ShowAnimationPose() noexcept {
    clipPoseApplied_ = true;
    clipLocalShown_ = true;
    FillAnimationPose(*LoadedSkinnedMesh(), MutableComponentSpace());
    // 새 애니메이션 pose라 섞기 결과는 없어졌다(PhysicsModule 9.5절 PH9d2).
    poseBlended_ = false;
    OnPoseWritten();
}

void SkeletalMeshComponent::EvaluateAnimationPose() noexcept {
    // 밖에서 받은 자세를 덮지 않는다. 그만둘 때 다시 평가한다.
    if (debugPose_) {
        return;
    }

    CatchUpShownPose();
    if (ComputeAnimationPose()) {
        ShowAnimationPose();
    }

    needsFreshPose_ = true;
}

void SkeletalMeshComponent::WarnPoseNotInterpolated(ErrorCode error) const noexcept {
    Log::Warning(skeletal_mesh_pose_update::LogSkeletalMeshPoseUpdate,
                 "Skinned mesh {Mesh} switches to its new pose without interpolation: {Error}",
                 GetSkinnedAsset().asset, ErrorCodeName(error));
}

} // namespace rocks
