#include <Animation/AnimationClip.generated.h>
#include <AnimationRuntime/Pose.h>
#include <Core/Diagnostics/Log.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/AnimationMode.generated.h>
#include <WorldIntegration/Components/ClipEventPhase.generated.h>
#include <WorldIntegration/Components/KinematicBonesUpdateToPhysics.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/PhysicsTransformUpdateMode.generated.h>
#include <WorldIntegration/Components/PoseableMeshComponent.generated.h>
#include <WorldIntegration/Components/PoseableMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshClipEvent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

namespace rocks {

namespace {

constexpr LogCategory LogPoseableMesh{"WorldIntegration.PoseableMesh"};

Result<void> PoseableInvalid() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

PoseableMeshComponent::PoseableMeshComponent(Allocator& allocator) noexcept
    : SkinnedMeshComponent(allocator), boneLocal_(allocator), poseBones_(allocator) {
}

Result<void> PoseableMeshComponent::RejectWhileFollowing(StringView api) const noexcept {
    if (LeaderPoseComponent().IsNull()) {
        return Result<void>::Success();
    }

    Log::Warning(LogPoseableMesh,
                 "{Api}: poseable mesh {Asset} follows a leader pose; set the leader's bones "
                 "instead",
                 api, GetSkinnedAsset().asset);
    return PoseableInvalid();
}

Result<uint32> PoseableMeshComponent::FindPoseBone(Name name) const noexcept {
    const int32 bone = BoneIndex(name);
    if (bone < 0 || static_cast<usize>(bone) >= boneLocal_.Size()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<uint32>::Success(static_cast<uint32>(bone));
}

Transform3d PoseableMeshComponent::ComponentWorld() const noexcept {
    return Transform(WorldQuaternion(), WorldLocation(), WorldScale3D()).ToTransform3d();
}

Transform3d PoseableMeshComponent::ComposeComponent(uint32 bone) const noexcept {
    // Tick이 쓰는 값과 같게 float로 루트부터 합성한다(FillComponentSpace와 같은 곱).
    const PoseSkeleton& bones = LoadedSkinnedMesh()->bones;
    const int32 parent = bones.ParentIndex(bone);
    if (parent < 0) {
        return boneLocal_[bone].ToTransform3d();
    }

    const Transform3f parentComponent =
        ComposeComponent(static_cast<uint32>(parent)).RoundToTransform3f();
    return Transform3f::MultiplyDiscardShear(boneLocal_[bone], parentComponent).ToTransform3d();
}

Result<void> PoseableMeshComponent::SetBoneTransformByName(Name name, const Transform& transform,
                                                           BoneSpace space) noexcept {
    if (auto allowed = RejectWhileFollowing("SetBoneTransformByName"); !allowed) {
        return allowed;
    }

    auto bone = FindPoseBone(name);
    if (!bone) {
        return Result<void>::Failure(bone.Error());
    }

    if (!transform.IsValid()) {
        return PoseableInvalid();
    }

    // UE :132–150: 월드 값은 컴포넌트 기준으로, 부모가 있으면 부모 component 변환 기준으로 바꾼다.
    Transform3d value = transform.ToTransform3d();
    if (space == BoneSpace::World) {
        value = value.RelativeToDiscardShear(ComponentWorld());
    }

    const int32 parent = LoadedSkinnedMesh()->bones.ParentIndex(bone.Value());
    if (parent >= 0) {
        value = value.RelativeToDiscardShear(ComposeComponent(static_cast<uint32>(parent)));
    }

    const Transform3f local = value.RoundToTransform3f();
    if (!local.IsValid()) {
        return PoseableInvalid();
    }

    boneLocal_[bone.Value()] = local;
    poseDirty_ = true;
    return Result<void>::Success();
}

Result<void> PoseableMeshComponent::SetBoneLocationByName(Name name, const Vec3d& location,
                                                          BoneSpace space) noexcept {
    auto current = GetBoneTransformByName(name, space);
    if (!current) {
        return Result<void>::Failure(current.Error());
    }

    Transform value = current.Value();
    value.translation = location;
    return SetBoneTransformByName(name, value, space);
}

Result<void> PoseableMeshComponent::SetBoneRotationByName(Name name,
                                                          const Rotator<double>& rotation,
                                                          BoneSpace space) noexcept {
    auto current = GetBoneTransformByName(name, space);
    if (!current) {
        return Result<void>::Failure(current.Error());
    }

    Transform value = current.Value();
    value.rotation = rotation.ToQuaternion();
    return SetBoneTransformByName(name, value, space);
}

Result<void> PoseableMeshComponent::SetBoneScaleByName(Name name, const Vec3d& scale,
                                                       BoneSpace space) noexcept {
    auto current = GetBoneTransformByName(name, space);
    if (!current) {
        return Result<void>::Failure(current.Error());
    }

    Transform value = current.Value();
    value.scale = scale;
    return SetBoneTransformByName(name, value, space);
}

Result<Transform> PoseableMeshComponent::GetBoneTransformByName(Name name,
                                                                BoneSpace space) const noexcept {
    const ObjectHandle leader = LeaderPoseComponent();
    if (!leader.IsNull() && HasWorld()) {
        // UE :197–216: leader가 SkeletalMeshComponent면 그 pose의 같은 이름 본이다.
        Result<Transform> fromLeader = Result<Transform>::Failure(ErrorCode::InvalidArgument);
        auto visited = GetWorld().With<SkeletalMeshComponent>(
            leader, [&](SkeletalMeshComponent& component) noexcept {
                const int32 bone = component.BoneIndex(name);
                if (bone >= 0) {
                    fromLeader = space == BoneSpace::World
                                     ? component.BoneWorldTransform(static_cast<uint32>(bone))
                                     : component.BoneComponentTransform(static_cast<uint32>(bone));
                }
            });
        if (!visited || !fromLeader) {
            Log::Warning(LogPoseableMesh,
                         "GetBoneTransformByName: poseable mesh {Asset} leader is not a skeletal "
                         "mesh component with that bone",
                         GetSkinnedAsset().asset);
            return Result<Transform>::Failure(ErrorCode::InvalidArgument);
        }

        return fromLeader;
    }

    auto bone = FindPoseBone(name);
    if (!bone) {
        return Result<Transform>::Failure(bone.Error());
    }

    const Transform3d component = ComposeComponent(bone.Value());
    if (space == BoneSpace::Component) {
        return Result<Transform>::Success(component.ToTransform());
    }

    return Result<Transform>::Success(
        Transform3d::MultiplyDiscardShear(component, ComponentWorld()).ToTransform());
}

Result<Vec3d> PoseableMeshComponent::GetBoneLocationByName(Name name,
                                                           BoneSpace space) const noexcept {
    auto current = GetBoneTransformByName(name, space);
    if (!current) {
        return Result<Vec3d>::Failure(current.Error());
    }

    return Result<Vec3d>::Success(current.Value().translation);
}

Result<Rotator<double>>
PoseableMeshComponent::GetBoneRotationByName(Name name, BoneSpace space) const noexcept {
    auto current = GetBoneTransformByName(name, space);
    if (!current) {
        return Result<Rotator<double>>::Failure(current.Error());
    }

    return Rotator<double>::TryFromQuaternion(current.Value().rotation);
}

Result<Vec3d> PoseableMeshComponent::GetBoneScaleByName(Name name, BoneSpace space) const noexcept {
    auto current = GetBoneTransformByName(name, space);
    if (!current) {
        return Result<Vec3d>::Failure(current.Error());
    }

    return Result<Vec3d>::Success(current.Value().scale);
}

Result<void> PoseableMeshComponent::ResetBoneTransformByName(Name name) noexcept {
    if (auto allowed = RejectWhileFollowing("ResetBoneTransformByName"); !allowed) {
        return allowed;
    }

    auto bone = FindPoseBone(name);
    if (!bone) {
        return Result<void>::Failure(bone.Error());
    }

    boneLocal_[bone.Value()] = LoadedSkinnedMesh()->bones.ReferenceLocal()[bone.Value()];
    poseDirty_ = true;
    return Result<void>::Success();
}

Result<void> PoseableMeshComponent::CopyPoseFromSkeletalComponent(ObjectHandle source) noexcept {
    if (auto allowed = RejectWhileFollowing("CopyPoseFromSkeletalComponent"); !allowed) {
        return allowed;
    }

    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (mesh == nullptr || boneLocal_.Size() != mesh->bones.BoneCount() || !HasWorld()) {
        return PoseableInvalid();
    }

    const PoseSkeleton& bones = mesh->bones;
    auto visited =
        GetWorld().With<SkeletalMeshComponent>(source, [&](SkeletalMeshComponent& from) noexcept {
            const Span<const Transform3f> sourceSpace = from.ComponentSpaceTransforms();
            const SkinnedMeshShared* sourceMesh = from.LoadedSkinnedMesh();
            // UE :258–262: 해제 중이라 pose가 비었으면 무동작이다.
            if (sourceMesh == nullptr || sourceSpace.IsEmpty() ||
                sourceSpace.Size() != sourceMesh->bones.BoneCount()) {
                return;
            }

            // source local = 부모 component 기준 상대(보이는 pose와 같은 값 — ERD113).
            auto sourceLocal = [&](uint32 bone) noexcept {
                const int32 parent = sourceMesh->bones.ParentIndex(bone);
                return parent < 0 ? sourceSpace[bone]
                                  : sourceSpace[bone].RelativeToDiscardShear(
                                        sourceSpace[static_cast<usize>(parent)]);
            };
            if (sourceMesh == mesh) {
                for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
                    boneLocal_[bone] = sourceLocal(bone);
                }
            } else {
                // UE :270–285: 참조 local 위에 같은 이름 본만 덮는다.
                const Span<const Transform3f> reference = bones.ReferenceLocal();
                for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
                    boneLocal_[bone] = reference[bone];
                }

                if (sourceMesh->names != mesh->names) {
                    Log::Warning(LogPoseableMesh,
                                 "Poseable mesh {Asset} and the copied skeletal mesh use "
                                 "different name pools; the reference pose is used",
                                 GetSkinnedAsset().asset);
                } else {
                    for (uint32 bone = 0; bone < sourceMesh->bones.BoneCount(); ++bone) {
                        const int32 target = bones.FindBone(sourceMesh->bones.BoneName(bone));
                        if (target >= 0) {
                            boneLocal_[static_cast<usize>(target)] = sourceLocal(bone);
                        }
                    }
                }
            }

            poseDirty_ = true;
        });
    if (!visited) {
        return Result<void>::Failure(visited.Error());
    }

    return Result<void>::Success();
}

void PoseableMeshComponent::OnPoseTick(const TickContext& context) noexcept {
    (void)context;
    // UE ShouldUpdateTransform(:330–334): 바뀐 때만 component 공간을 다시 만든다.
    if (poseDirty_) {
        ApplyLocalPose();
    }
}

void PoseableMeshComponent::OnSkinnedMeshChanged() noexcept {
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (mesh == nullptr) {
        boneLocal_.Clear();
        poseBones_.Clear();
        poseDirty_ = false;
        return;
    }

    // UE AllocateTransformData(:20–42): 본 수가 다를 때만 참조 local로 다시 채운다.
    const PoseSkeleton& bones = mesh->bones;
    if (boneLocal_.Size() != bones.BoneCount()) {
        boneLocal_.Clear();
        poseBones_.Clear();
        if (!boneLocal_.TryAppend(bones.ReferenceLocal()) ||
            !poseBones_.TryResize(bones.BoneCount())) {
            Log::Warning(LogPoseableMesh, "Poseable mesh {Asset} local pose could not be allocated",
                         GetSkinnedAsset().asset);
            boneLocal_.Clear();
            poseBones_.Clear();
            return;
        }

        for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
            poseBones_[bone] = static_cast<uint16>(bone);
        }
    }

    ApplyLocalPose();
}

void PoseableMeshComponent::OnLeaderPoseChanged() noexcept {
    // UE: follower가 되면 AllocateTransformData가 거짓이라 local을 비우고, 떼면 본 수가 달라 참조
    // local로 다시 채운다 — 걸 때도 뗄 때도 참조 local이다(보이는 pose와 local이 어긋나지 않게).
    poseDirty_ = false;
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    if (mesh == nullptr || boneLocal_.Size() != mesh->bones.BoneCount()) {
        return;
    }

    const Span<const Transform3f> reference = mesh->bones.ReferenceLocal();
    for (usize bone = 0; bone < boneLocal_.Size(); ++bone) {
        boneLocal_[bone] = reference[bone];
    }

    ApplyLocalPose();
}

void PoseableMeshComponent::ApplyLocalPose() noexcept {
    poseDirty_ = false;
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    const Span<Transform3f> component = MutableComponentSpace();
    // follower는 leader pose를 쓴다(기반이 옮긴다 — local은 둔다).
    if (mesh == nullptr || !LeaderPoseComponent().IsNull() ||
        boneLocal_.Size() != mesh->bones.BoneCount() || component.Size() != boneLocal_.Size()) {
        return;
    }

    FillComponentSpace(mesh->bones, boneLocal_.View(), poseBones_.View(), component);
    MarkSkinningDirty();
    InvalidateBounds();
    NotifyChildSocketsChanged();
}

} // namespace rocks
