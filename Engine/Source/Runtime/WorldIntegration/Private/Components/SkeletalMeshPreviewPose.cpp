#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshPreviewPose.h"

#include "SkeletalMeshAnimationCompositions.h"

#include <Animation/AnimationClip.generated.h>
#include <AnimationRuntime/Pose.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Base/Types.h>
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
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

// 편집 미리 보기의 본 옮기기다(Docs/Design/EngineRuntime 38.16절).
namespace rocks {

namespace skeletal_mesh_preview_pose {

// pose는 float이므로 좁힌 값이 유효해야 한다.
bool IsUsable(const PreviewBoneOffset& value) noexcept {
    return !value.bone.IsNone() && value.offset.RoundToTransform3f().IsValid();
}

} // namespace skeletal_mesh_preview_pose

SkeletalMeshPreviewPose::SkeletalMeshPreviewPose(Allocator& allocator) noexcept
    : offsets(allocator), kept(allocator) {
}

Result<void> SkeletalMeshPreviewPose::Set(const PreviewBoneOffset& value) noexcept {
    for (PreviewBoneOffset& present : offsets) {
        if (present.bone == value.bone) {
            present.offset = value.offset;
            return Result<void>::Success();
        }
    }

    // 칸을 먼저 늘린다. 뒤의 추가가 실패하면 되돌린다.
    if (auto sized = kept.TryResize(offsets.Size() + 1); !sized) {
        return sized;
    }

    auto added = offsets.TryPushBack(value);
    if (!added) {
        (void)kept.TryPopBack();
    }

    return added;
}

const PreviewBoneOffset* SkeletalMeshPreviewPose::Find(Name bone) const noexcept {
    for (const PreviewBoneOffset& present : offsets) {
        if (present.bone == bone) {
            return &present;
        }
    }

    return nullptr;
}

bool SkeletalMeshPreviewPose::Remove(Name bone) noexcept {
    for (usize index = 0; index < offsets.Size(); ++index) {
        if (offsets[index].bone == bone) {
            (void)offsets.TryRemoveAt(index);
            (void)kept.TryPopBack();
            return true;
        }
    }

    return false;
}

void SkeletalMeshPreviewPose::Fill(const PoseSkeleton& bones, Span<const uint16> required,
                                   Span<Transform3f> local, Span<Transform3f> component) noexcept {
    for (usize index = 0; index < offsets.Size(); ++index) {
        const int32 bone = bones.FindBone(offsets[index].bone);
        if (bone < 0) {
            continue;
        }

        Transform3f& value = local[static_cast<usize>(bone)];
        kept[index] = value;
        value = Transform3f::MultiplyDiscardShear(offsets[index].offset.RoundToTransform3f(),
                                                  kept[index]);
    }

    FillComponentSpace(bones, local, required, component);
    // 관성 블렌드와 다음 평가는 옮기지 않은 자세를 읽는다.
    for (usize index = 0; index < offsets.Size(); ++index) {
        const int32 bone = bones.FindBone(offsets[index].bone);
        if (bone >= 0) {
            local[static_cast<usize>(bone)] = kept[index];
        }
    }
}

Result<void> SkeletalMeshComponent::SetPreviewBoneOffset(Name bone,
                                                         const Transform& offset) noexcept {
    const PreviewBoneOffset value{bone, offset};
    if (!skeletal_mesh_preview_pose::IsUsable(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto made = MakePreviewPose(); !made) {
        return made;
    }

    if (auto set = previewPose_->Set(value); !set) {
        return set;
    }

    RefreshPreviewPose();
    return Result<void>::Success();
}

Result<void>
SkeletalMeshComponent::SetPreviewBoneOffsets(Span<const PreviewBoneOffset> offsets) noexcept {
    if (offsets.IsEmpty()) {
        ClearPreviewBoneOffsets();
        return Result<void>::Success();
    }

    // 지금 목록을 그대로 받을 수도 있으므로 새 목록을 만들어 바꾼다.
    SkeletalMeshPreviewPose next(clipLocal_.GetAllocator());
    for (const PreviewBoneOffset& value : offsets) {
        if (!skeletal_mesh_preview_pose::IsUsable(value) || next.Find(value.bone) != nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto set = next.Set(value); !set) {
            return set;
        }
    }

    if (auto made = MakePreviewPose(); !made) {
        return made;
    }

    *previewPose_ = Move(next);
    RefreshPreviewPose();
    return Result<void>::Success();
}

Span<const PreviewBoneOffset> SkeletalMeshComponent::PreviewBoneOffsets() const noexcept {
    return previewPose_ ? previewPose_->offsets.View() : Span<const PreviewBoneOffset>();
}

Optional<Transform> SkeletalMeshComponent::FindPreviewBoneOffset(Name bone) const noexcept {
    const PreviewBoneOffset* found = previewPose_ ? previewPose_->Find(bone) : nullptr;
    return found != nullptr ? Optional<Transform>(found->offset) : Optional<Transform>();
}

Optional<Transform> SkeletalMeshComponent::FindPreviewBoneBase(Name bone) const noexcept {
    const SkinnedMeshShared* mesh = LoadedSkinnedMesh();
    const Span<const Transform3f> component = ComponentSpaceTransforms();
    const int32 index = mesh != nullptr ? mesh->bones.FindBone(bone) : -1;
    if (index < 0 || component.Size() != mesh->bones.BoneCount()) {
        return {};
    }

    const usize slot = static_cast<usize>(index);
    if (!clipLocalShown_) {
        // 참조 자세이거나 밖에서 쓴 자세다.
        return component[slot].ToTransform();
    }

    const int32 parent = mesh->bones.ParentIndex(static_cast<uint32>(index));
    const Transform3f base =
        parent < 0 ? ShownLocalPose()[slot]
                   : Transform3f::MultiplyDiscardShear(ShownLocalPose()[slot],
                                                       component[static_cast<usize>(parent)]);
    return base.ToTransform();
}

bool SkeletalMeshComponent::RemovePreviewBoneOffset(Name bone) noexcept {
    if (!previewPose_ || !previewPose_->Remove(bone)) {
        return false;
    }

    RefreshPreviewPose();
    return true;
}

void SkeletalMeshComponent::ClearPreviewBoneOffsets() noexcept {
    if (PreviewBoneOffsets().IsEmpty()) {
        return;
    }

    previewPose_->offsets.Clear();
    previewPose_->kept.Clear();
    RefreshPreviewPose();
}

Result<void> SkeletalMeshComponent::MakePreviewPose() noexcept {
    if (previewPose_) {
        return Result<void>::Success();
    }

    Allocator& allocator = clipLocal_.GetAllocator();
    auto made = UniquePtr<SkeletalMeshPreviewPose>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    previewPose_ = Move(made.Value());
    return Result<void>::Success();
}

void SkeletalMeshComponent::RefreshPreviewPose() noexcept {
    previewPose_->changed = true;
    // 평가할 수 없으면 다시 평가할 수 있게 된 뒤의 Tick이 맞춘다. 시간을 진행하는 중에 평가하면
    // 관성 블렌드가 이번 시간을 진행 전 자세로 쓴다.
    if (CanAnimate() && !isAnimationBusy_) {
        EvaluateAnimationPose();
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
