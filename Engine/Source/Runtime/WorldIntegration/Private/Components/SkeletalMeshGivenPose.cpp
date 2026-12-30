#include "SkeletalMeshGivenPose.h"

#include <AnimationRuntime/RequiredBones.h>
#include <Core/Assert.h>
#include <Core/Move.h>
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

#include "SkeletalMeshAnimationCompositions.h"

// 다른 컴포넌트가 pose를 주는 자리다(Docs/Design/ControlRig 12.4절).
namespace rocks {

namespace skeletal_mesh_given_pose {

// 주는 쪽이 놓지 않고 없어졌으면 자리는 비어 있다.
bool IsLiveSource(World& world, ObjectHandle source) noexcept {
    bool isLive = false;
    (void)world.With<Component>(source, [&](const Component& component) noexcept {
        isLive = component.IsRegistered() && component.GetState() != ComponentState::PendingDestroy;
    });
    return isLive;
}

} // namespace skeletal_mesh_given_pose

SkeletalMeshGivenPose::SkeletalMeshGivenPose(Allocator& allocator, ObjectHandle source) noexcept
    : source_(source), local_(allocator), channels_(allocator) {
}

Result<void> SkeletalMeshGivenPose::Give(Span<const Transform3f> local,
                                         const PoseChannels& channels) noexcept {
    if (auto sized = local_.TryResize(local.Size()); !sized) {
        return sized;
    }

    if (auto copied = channels_.TryAssign(channels); !copied) {
        return copied;
    }

    for (usize bone = 0; bone < local.Size(); ++bone) {
        local_[bone] = local[bone];
    }

    hasPose_ = true;
    return Result<void>::Success();
}

void SkeletalMeshGivenPose::CopyTo(const RequiredBones& required,
                                   Span<Transform3f> out) const noexcept {
    ROCKS_ASSERT(hasPose_ && out.Size() == local_.Size());
    for (const uint16 bone : required.Evaluate()) {
        out[bone] = local_[bone];
    }
}

// --- 컴포넌트 ---

Result<void> SkeletalMeshComponent::CanTakePose(ObjectHandle source) const noexcept {
    if (source.IsNull() || source == Handle()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (PoseSource() == source) {
        return Result<void>::Success();
    }

    if (!IsRegistered() || GetState() == ComponentState::PendingDestroy ||
        LoadedSkinnedMesh() == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (givenPose_ && skeletal_mesh_given_pose::IsLiveSource(GetWorld(), givenPose_->Source())) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (!LeaderPoseComponent().IsNull()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::TakePose(ObjectHandle source) noexcept {
    if (auto allowed = CanTakePose(source); !allowed || PoseSource() == source) {
        return allowed;
    }

    Allocator& allocator = clipLocal_.GetAllocator();
    auto made = UniquePtr<SkeletalMeshGivenPose>::TryMake(allocator, allocator, source);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    // 자리를 먼저 채운다. 아래의 처리기가 시작하려는 재생은 이제 거절된다.
    givenPose_ = Move(made.Value());
    needsFreshPose_ = true;
    RefreshMainPlayback();
    if (animationCompositions_) {
        animationCompositions_->Reset(*this, false);
    }

    // 처리기가 자리를 놓았거나 메시를 뗐을 수 있다.
    if (PoseSource() != source) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    ForgetInertialPose();
    keptRootMotion_.Reset();
    ForgetRootMotionSources();
    StopAttributeMotion();
    return Result<void>::Success();
}

Result<void> SkeletalMeshComponent::GivePose(ObjectHandle source, Span<const Transform3f> local,
                                             const PoseChannels& channels) noexcept {
    if (source.IsNull() || PoseSource() != source) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const SkinnedMeshShared* const mesh = LoadedSkinnedMesh();
    if (mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 속성은 본의 순서로 들어 있어 마지막 것의 본 번호가 가장 크다.
    const usize boneCount = mesh->bones.BoneCount();
    const Span<const AnimationAttribute> attributes = channels.attributes.Values();
    if (local.Size() != boneCount ||
        (!attributes.IsEmpty() && attributes.Last().key.bone >= boneCount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return givenPose_->Give(local, channels);
}

void SkeletalMeshComponent::ReleasePose(ObjectHandle source) noexcept {
    if (source.IsNull() || PoseSource() != source) {
        return;
    }

    givenPose_.Reset();
    const WorldState state = GetWorld().State();
    if (GetState() == ComponentState::PendingDestroy || state == WorldState::TearingDown ||
        state == WorldState::Destroyed) {
        // 곧 없어질 메시는 재생을 다시 시작하지 않는다.
        return;
    }

    needsFreshPose_ = true;
    ForgetInertialPose();
    // 처음부터 다시 재생한다. 로드를 기다리는 동안은 참조 pose다.
    ShowRemainingPose();
    RefreshMainPlayback();
}

ObjectHandle SkeletalMeshComponent::PoseSource() const noexcept {
    return givenPose_ ? givenPose_->Source() : ObjectHandle{};
}

bool SkeletalMeshComponent::HoldsPoseOf(ObjectHandle source) const noexcept {
    return HasGivenPose() && givenPose_->Source() == source;
}

bool SkeletalMeshComponent::HasGivenPose() const noexcept {
    return givenPose_ && givenPose_->HasPose();
}

bool SkeletalMeshComponent::PlaysAsGraph() const noexcept {
    return !givenPose_ && animationMode_ == rocks::AnimationMode::AnimationGraph;
}

bool SkeletalMeshComponent::PlaysAsSingleNode() const noexcept {
    return !givenPose_ && animationMode_ == rocks::AnimationMode::AnimationSingleNode;
}

uint32 SkeletalMeshComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                       void* user) noexcept {
    uint32 changed = 0;
    if (givenPose_) {
        ObjectHandle source = givenPose_->Source();
        changed = RemapRegenerationHandle(source, remap, user);
        givenPose_->SetSource(source);
    }

    return changed + SkinnedMeshComponent::RemapRegenerationHandles(remap, user);
}

} // namespace rocks
