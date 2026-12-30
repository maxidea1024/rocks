#include <Animation/AnimationClip.generated.h>
#include <Animation/AttributeRootMotion.h>
#include <Animation/RootMotionMode.h>
#include <AnimationRuntime/Attributes/AnimationAttributeSet.h>
#include <AnimationRuntime/Attributes/AnimationAttributeValue.h>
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
#include "SkeletalMeshAttributeMotion.h"
#include "SkeletalMeshGivenPose.h"
#include "SkeletalMeshScriptNames.h"

// 자세의 속성 RootMotionDelta로 Actor를 옮기는 부분이다(Docs/Design/MotionWarping 4.6절).
namespace rocks {

namespace skeletal_mesh_attribute_root_motion {

constexpr LogCategory LogSkeletalMeshAttributeRootMotion{
    "WorldIntegration.SkeletalMeshAttributeRootMotion"};

} // namespace skeletal_mesh_attribute_root_motion

void SkeletalMeshComponent::OnAttributeRootMotionAssigned() noexcept {
    if (attributeRootMotion_ == rocks::AttributeRootMotion::Off) {
        attributeMotion_.Reset();
    }
}

bool SkeletalMeshComponent::IsMovedByAttribute() const noexcept {
    return attributeMotion_ && attributeMotion_->IsMoving() && !givenPose_ && CanAnimate() &&
           !pauseAnims_ && rootMotionMode_ != rocks::RootMotionMode::None &&
           rootMotionMode_ != rocks::RootMotionMode::Discard;
}

void SkeletalMeshComponent::AddAttributeMotionTime(double deltaSeconds) noexcept {
    // 받은 자세의 속성은 준 쪽의 움직임이다. 시간을 세지 않으면 그 자세는 모으지 않는다.
    if (attributeRootMotion_ == rocks::AttributeRootMotion::Off || givenPose_) {
        return;
    }

    if (!attributeMotion_) {
        auto made = UniquePtr<SkeletalMeshAttributeMotion>::TryMake(clipLocal_.GetAllocator());
        if (!made) {
            Log::Warning(
                skeletal_mesh_attribute_root_motion::LogSkeletalMeshAttributeRootMotion,
                "Attribute root motion of skinned mesh {Mesh} was not used this frame: {Error}",
                GetSkinnedAsset().asset, ErrorCodeName(made.Error()));
            return;
        }

        attributeMotion_ = Move(made.Value());
    }

    attributeMotion_->AddTime(deltaSeconds);
}

void SkeletalMeshComponent::TakeAttributeMotion() noexcept {
    if (!attributeMotion_) {
        return;
    }

    constexpr uint16 RootBone = 0;
    const AnimationAttributeSet& attributes = clipChannels_.attributes;
    const AnimationAttributeValue* const found =
        attributes.IsEmpty()
            ? nullptr
            : attributes.Find({RootBone, skeletal_mesh_script::FindName(*this, "RootMotionDelta"),
                               AnimationAttributeType::Transform});
    if (found == nullptr) {
        attributeMotion_->TakePose(nullptr);
        return;
    }

    Transform3f delta = found->Get<Transform3f>();
    const auto rotation = delta.rotation.TryNormalize();
    if (!rotation || !delta.translation.IsFinite()) {
        if (attributeMotion_->TakeInvalidReport()) {
            Log::Warning(skeletal_mesh_attribute_root_motion::LogSkeletalMeshAttributeRootMotion,
                         "Attribute RootMotionDelta of skinned mesh {Mesh} is not a valid movement "
                         "and does not move the actor",
                         GetSkinnedAsset().asset);
        }

        attributeMotion_->TakePose(nullptr);
        return;
    }

    delta.rotation = rotation.Value();
    attributeMotion_->TakePose(&delta);
}

Optional<Transform3f>
SkeletalMeshComponent::AdvanceAttributeMotion(double deltaSeconds, bool compositionMoves) noexcept {
    if (!attributeMotion_ || !attributeMotion_->IsMoving() || !CanAnimate() || pauseAnims_) {
        return {};
    }

    // 쓰지 않는 움직임도 흘려보낸다. 남겨 두면 다시 쓸 때 한꺼번에 나온다.
    const bool isUsed = !compositionMoves && IsMovedByAttribute();
    const Transform3f moved = attributeMotion_->Advance(attributeRootMotion_, deltaSeconds);
    return isUsed ? Optional<Transform3f>(moved) : Optional<Transform3f>();
}

void SkeletalMeshComponent::StopAttributeMotion() noexcept {
    if (attributeMotion_) {
        attributeMotion_->Stop();
    }
}

} // namespace rocks
