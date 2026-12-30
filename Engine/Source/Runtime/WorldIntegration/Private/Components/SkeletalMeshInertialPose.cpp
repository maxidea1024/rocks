#include "SkeletalMeshInertialPose.h"

#include "SkeletalMeshAnimationCompositions.h"
#include "SkeletalMeshGraphPlayback.h"

#include <AnimationRuntime/Composition/AnimationCompositionInertialRequest.h>
#include <AnimationRuntime/CurveSet.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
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
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

// 컴포지션과 그래프가 부탁한 관성 블렌드를 컴포넌트의 마지막 pose에
// 적용한다(Docs/Design/AnimationGraph 15.8절).
namespace rocks {

namespace skeletal_mesh_inertial_pose {

constexpr LogCategory LogSkeletalMeshInertialPose{"WorldIntegration.SkeletalMeshInertialPose"};

void WarnNotBlended(const SkeletalMeshComponent& owner, ErrorCode error) noexcept {
    Log::Warning(LogSkeletalMeshInertialPose,
                 "Skinned mesh {Mesh} switches its pose without an inertial blend: {Error}",
                 owner.GetSkinnedAsset().asset, ErrorCodeName(error));
}

// owner의 Actor가 붙어 있는 Actor다(UE AActor::GetAttachParentActor). 붙어 있지 않으면 비어 있다.
ObjectHandle AttachParentActor(const SkeletalMeshComponent& owner) noexcept {
    World& world = owner.GetWorld();
    const auto root = world.With<Actor>(
        owner.GetOwner(), [](const Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root) {
        return {};
    }

    const auto parent = world.With<SceneComponent>(
        root.Value(), [](const SceneComponent& scene) noexcept { return scene.Parent(); });
    if (!parent) {
        return {};
    }

    const auto actor = world.With<SceneComponent>(
        parent.Value(), [](const SceneComponent& scene) noexcept { return scene.GetOwner(); });
    return actor ? actor.Value() : ObjectHandle{};
}

} // namespace skeletal_mesh_inertial_pose

SkeletalMeshInertialPose::SkeletalMeshInertialPose(Allocator& allocator) noexcept
    : inertializer_(allocator) {
}

Result<void> SkeletalMeshInertialPose::Request(const AnimationInertialRequest& request) noexcept {
    auto requested = inertializer_.Request(request.seconds, request.boneProfile);
    if (requested) {
        fromComposition_ = fromComposition_ || request.fromComposition;
    }

    return requested;
}

PoseInertializerFrame SkeletalMeshInertialPose::MakeFrame(const SkeletalMeshComponent& owner,
                                                          const SkinnedMeshShared& mesh,
                                                          const RequiredBones& required) noexcept {
    PoseInertializerFrame frame;
    frame.bones = &mesh.bones;
    frame.required = &required;
    frame.componentToWorld.translation = owner.WorldLocation();
    frame.componentToWorld.rotation = owner.WorldQuaternion();
    frame.componentToWorld.scale = owner.WorldScale3D();
    frame.attachParent = skeletal_mesh_inertial_pose::AttachParentActor(owner);
    frame.teleportDistance = owner.GetTeleportDistanceThreshold();
    return frame;
}

Result<void> SkeletalMeshInertialPose::Seed(const SkeletalMeshComponent& owner,
                                            const SkinnedMeshShared& mesh,
                                            const RequiredBones& required,
                                            Span<const Transform3f> local,
                                            const CurveSet& curves) noexcept {
    if (!inertializer_.IsActive() || inertializer_.HasHistory()) {
        return Result<void>::Success();
    }

    return inertializer_.Seed(MakeFrame(owner, mesh, required), local, curves);
}

Result<void> SkeletalMeshInertialPose::Apply(const SkeletalMeshComponent& owner,
                                             const SkinnedMeshShared& mesh,
                                             const RequiredBones& required, double seconds,
                                             Span<Transform3f> local, CurveSet& curves) noexcept {
    inertializer_.AddTime(static_cast<float>(seconds));
    auto applied = inertializer_.Apply(MakeFrame(owner, mesh, required), local, curves);
    fromComposition_ = fromComposition_ && inertializer_.IsActive();
    return applied;
}

void SkeletalMeshInertialPose::Forget() noexcept {
    inertializer_.Reset();
    fromComposition_ = false;
}

void SkeletalMeshInertialPose::ForgetHistory() noexcept {
    inertializer_.ForgetHistory();
    fromComposition_ = fromComposition_ && inertializer_.IsActive();
}

// --- 컴포넌트 ---

Result<void> SkeletalMeshComponent::EnsureInertialPose() noexcept {
    if (inertialPose_) {
        return Result<void>::Success();
    }

    Allocator& allocator = clipLocal_.GetAllocator();
    auto made = UniquePtr<SkeletalMeshInertialPose>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    inertialPose_ = Move(made.Value());
    return Result<void>::Success();
}

void SkeletalMeshComponent::RequestInertialBlend(const AnimationInertialRequest& request) noexcept {
    auto requested = EnsureInertialPose();
    if (requested) {
        requested = inertialPose_->Request(request);
    }

    if (!requested) {
        skeletal_mesh_inertial_pose::WarnNotBlended(*this, requested.Error());
    }
}

void SkeletalMeshComponent::TakeCompositionInertialRequests() noexcept {
    if (!animationCompositions_) {
        return;
    }

    for (const AnimationCompositionInertialRequest& asked :
         animationCompositions_->InertialRequests()) {
        AnimationInertialRequest request;
        request.seconds = asked.duration;
        request.boneProfile = asked.boneProfile;
        request.fromComposition = true;
        RequestInertialBlend(request);
    }

    animationCompositions_->ClearInertialRequests();
}

void SkeletalMeshComponent::SeedInertialPose(const SkinnedMeshShared& mesh,
                                             Span<const Transform3f> local,
                                             const CurveSet& curves) noexcept {
    if (!inertialPose_) {
        return;
    }

    if (auto seeded = inertialPose_->Seed(*this, mesh, clipRequired_, local, curves); !seeded) {
        skeletal_mesh_inertial_pose::WarnNotBlended(*this, seeded.Error());
    }
}

void SkeletalMeshComponent::ApplyInertialPose(const SkinnedMeshShared& mesh) noexcept {
    const double seconds = secondsSincePose_;
    secondsSincePose_ = 0.0;
    if (!inertialPose_) {
        return;
    }

    if (auto applied = inertialPose_->Apply(*this, mesh, clipRequired_, seconds, clipLocal_.View(),
                                            clipChannels_.curves);
        !applied) {
        Log::Warning(skeletal_mesh_inertial_pose::LogSkeletalMeshInertialPose,
                     "Skinned mesh {Mesh} ended its inertial blend early: {Error}",
                     GetSkinnedAsset().asset, ErrorCodeName(applied.Error()));
    }
}

void SkeletalMeshComponent::ForgetInertialPose() noexcept {
    secondsSincePose_ = 0.0;
    if (inertialPose_) {
        inertialPose_->Forget();
    }

    if (animationCompositions_) {
        animationCompositions_->ClearInertialRequests();
    }
}

void SkeletalMeshComponent::ForgetInertialPoseHistory() noexcept {
    secondsSincePose_ = 0.0;
    if (inertialPose_) {
        inertialPose_->ForgetHistory();
    }
}

bool SkeletalMeshComponent::HasCompositionInertia() const noexcept {
    return (inertialPose_ && inertialPose_->IsActiveForComposition()) ||
           (IsAnimationGraphPlaying() && graphPlayback_->Instance().HasCompositionInertia()) ||
           (animationCompositions_ && !animationCompositions_->InertialRequests().IsEmpty());
}

bool SkeletalMeshComponent::IsShowingAnimationCompositions() const noexcept {
    return (animationCompositions_ && !animationCompositions_->IsIdle()) || HasCompositionInertia();
}

bool SkeletalMeshComponent::NeedsPoseEvaluation() const noexcept {
    return HasGivenPose() || hasClipBinding_ || IsAnimationGraphPlaying() ||
           IsShowingAnimationCompositions() || (inertialPose_ && inertialPose_->IsActive()) ||
           RunsPostProcess();
}

} // namespace rocks
