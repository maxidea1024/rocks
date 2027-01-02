#include "NamedItems.h"
#include "PosedSkeleton.h"

#include <Core/Move.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/RetargetPose.generated.h>
#include <PoseRetarget/RetargetSkeleton.h>
#include <PoseRetargetTools/RetargetPoseCapture.h>
#include <PoseRetargetTools/RetargetPoseEdit.h>

// 클립의 한 프레임에서 리타깃 pose를 만드는 일이다(Docs/Design/PoseRetarget 7.3절).
namespace rocks {

namespace {

// captured의 골반의 component 변환이다.
Transform3d PelvisComponent(const IkHierarchy& bones, Span<const Transform3f> captured,
                            uint32 pelvis) noexcept {
    Transform3d component = captured[pelvis].ToTransform3d();
    for (int32 at = bones.ParentIndex(pelvis); at >= 0;
         at = bones.ParentIndex(static_cast<uint32>(at))) {
        component = Transform3d::MultiplyDiscardShear(
            component, captured[static_cast<usize>(at)].ToTransform3d());
    }

    return component;
}

bool AreUsable(Span<const Transform3f> captured) noexcept {
    for (const Transform3f& one : captured) {
        if (!one.translation.IsFinite() || !one.scale.IsFinite() || !one.rotation.TryNormalize()) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<Name> CaptureRetargetPose(PoseRetarget& retarget, RetargetSide side, StringView name,
                                 const RetargetAlignSide& reference,
                                 Span<const Transform3f> captured, NamePool& names) noexcept {
    Array<RetargetPose>& poses = RetargetPosesOf(retarget, side);
    Allocator& allocator = poses.GetAllocator();
    retarget_edit_detail::PosedSkeleton skeleton(allocator);
    if (auto built = skeleton.Build(reference, nullptr); !built) {
        return Result<Name>::Failure(built.Error());
    }

    if (captured.Size() != reference.referenceLocal.Size() || !AreUsable(captured)) {
        return Result<Name>::Failure(ErrorCode::InvalidArgument);
    }

    const IkHierarchy& bones = skeleton.Bones();
    const int32 pelvis = skeleton.Pelvis();
    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        // 골반 위의 본은 기준 pose에 남는다.
        if (bones.IsVirtual(bone) ||
            (pelvis >= 0 && bones.IsAncestorOrSelf(bone, static_cast<uint32>(pelvis)))) {
            continue;
        }

        skeleton.SetLocalRotation(bone, Quatd(captured[bone].rotation).TryNormalize().Value());
    }

    RetargetPose made(allocator);
    Vec3 offset = Vec3::Zero();
    if (pelvis >= 0) {
        const uint32 bone = static_cast<uint32>(pelvis);
        const Transform3d component = PelvisComponent(bones, captured, bone);
        offset = Vec3(component.translation - skeleton.ReferenceComponent(bone).translation);
        auto rotation =
            (skeleton.ParentRotation(bone).Conjugate() * component.rotation).TryNormalize();
        if (!rotation || !offset.IsFinite()) {
            return Result<Name>::Failure(ErrorCode::InvalidArgument);
        }

        skeleton.SetLocalRotation(bone, rotation.Value());
    }

    if (auto written = skeleton.Write(made); !written) {
        return Result<Name>::Failure(written.Error());
    }

    auto chosen = retarget_edit_detail::ChooseItemName(poses, name, names);
    if (!chosen) {
        return chosen;
    }

    made.name = chosen.Value();
    made.pelvisOffset = offset;
    if (auto added = poses.TryPushBack(Move(made)); !added) {
        return Result<Name>::Failure(added.Error());
    }

    SelectedRetargetPose(retarget, side) = chosen.Value();
    return chosen;
}

} // namespace rocks
