#include "SkeletalMeshAnimationCompositions.h"

#include <Animation/Composition/CompositionBlendMode.h>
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

// 재생기가 요청한 관성 블렌드를 컴포넌트의 마지막 pose에 적용한다(Docs/Design/AnimationComposition
// 7.4절). 계산은 PoseInertializer가 한다.
namespace rocks {

namespace skeletal_mesh_animation_composition_inertia {

constexpr LogCategory LogSkeletalMeshAnimationCompositionInertia{
    "WorldIntegration.SkeletalMeshAnimationCompositionInertia"};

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

} // namespace skeletal_mesh_animation_composition_inertia

Result<void> SkeletalMeshAnimationCompositions::EnsureInertializer() noexcept {
    if (inertializer_) {
        return Result<void>::Success();
    }

    auto made = UniquePtr<PoseInertializer>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    inertializer_ = Move(made.Value());
    return Result<void>::Success();
}

void SkeletalMeshAnimationCompositions::PrepareInertializer(const LoadedAsset& loaded) noexcept {
    const AnimationCompositionShared* data = loaded.composition.Get();
    if (data != nullptr && (data->blendIn.mode == CompositionBlendMode::Inertial ||
                            data->blendOut.mode == CompositionBlendMode::Inertial)) {
        // 실패해도 재생할 때 다시 만든다. 처음 관성 블렌드가 속도 없이 시작할 뿐이다.
        (void)EnsureInertializer();
    }
}

PoseInertializerFrame
SkeletalMeshAnimationCompositions::MakeInertializerFrame(const SkeletalMeshComponent& owner,
                                                         const SkinnedMeshShared& mesh,
                                                         const RequiredBones& required) noexcept {
    PoseInertializerFrame frame;
    frame.bones = &mesh.bones;
    frame.required = &required;
    frame.componentToWorld.translation = owner.WorldLocation();
    frame.componentToWorld.rotation = owner.WorldQuaternion();
    frame.componentToWorld.scale = owner.WorldScale3D();
    frame.attachParent = skeletal_mesh_animation_composition_inertia::AttachParentActor(owner);
    frame.teleportDistance = owner.GetTeleportDistanceThreshold();
    return frame;
}

void SkeletalMeshAnimationCompositions::SeedInertialBlend(const SkeletalMeshComponent& owner,
                                                          const SkinnedMeshShared& mesh,
                                                          const RequiredBones& required,
                                                          Span<const Transform3f> local,
                                                          const CurveSet& curves) noexcept {
    if (player_.InertialRequests().IsEmpty() || (inertializer_ && inertializer_->HasHistory())) {
        return;
    }

    auto seeded = EnsureInertializer();
    if (seeded) {
        seeded = inertializer_->Seed(MakeInertializerFrame(owner, mesh, required), local, curves);
    }

    if (!seeded) {
        Log::Warning(
            skeletal_mesh_animation_composition_inertia::LogSkeletalMeshAnimationCompositionInertia,
            "Skinned mesh {Mesh} switches its pose without an inertial blend: {Error}",
            owner.GetSkinnedAsset().asset, ErrorCodeName(seeded.Error()));
    }
}

Result<void> SkeletalMeshAnimationCompositions::ApplyInertialBlend(
    const SkeletalMeshComponent& owner, const SkinnedMeshShared& mesh,
    const RequiredBones& required, Span<Transform3f> local, CurveSet& curves) noexcept {
    const double seconds = secondsSincePose_;
    secondsSincePose_ = 0.0;
    Result<void> result = Result<void>::Success();
    if (inertializer_) {
        for (const AnimationCompositionInertialRequest& request : player_.InertialRequests()) {
            if (result) {
                result = inertializer_->Request(request.duration, request.boneProfile);
            }
        }

        inertializer_->AddTime(static_cast<float>(seconds));
        if (result) {
            result =
                inertializer_->Apply(MakeInertializerFrame(owner, mesh, required), local, curves);
        } else {
            inertializer_->Reset();
        }
    }

    player_.ClearInertialRequests();
    return result;
}

void SkeletalMeshAnimationCompositions::ForgetPose() noexcept {
    player_.ClearInertialRequests();
    ForgetPoseHistory();
}

void SkeletalMeshAnimationCompositions::ForgetPoseHistory() noexcept {
    secondsSincePose_ = 0.0;
    if (inertializer_) {
        inertializer_->Reset();
    }
}

} // namespace rocks
