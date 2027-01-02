#include "../../../Runtime/IkRig/Tests/IkTestRig.h"
#include "RetargetAlignBench.h"

#include <Core/Move.h>
#include <PoseRetarget/RetargetBoneRotation.h>
#include <PoseRetargetTools/RetargetPoseAlign.h>

namespace rocks::retarget_test {

AlignBench::AlignBench() noexcept
    : sourcePose(scene.allocator), targetPose(scene.allocator), issues(scene.allocator) {
    sourcePose.name = scene.Intern("SourcePose");
    targetPose.name = scene.Intern("TargetPose");
}

void AlignBench::TurnAll(RetargetSide side, RandomStream& random, double angle) noexcept {
    const TestSkeleton& skeleton = Skeleton(side);
    for (uint32 bone = 0; bone < skeleton.Count(); ++bone) {
        const Vec3d axis = ik_test::RandomVector(random, 1.0).NormalizedOr(Vec3d::UnitX());
        const Quatd rotation = Quatd::FromUnitAxisAngle(axis, angle * random.NextDouble01());
        scene.ready =
            scene.ready &&
            Pose(side)
                .rotations.TryPushBack(RetargetBoneRotation{skeleton.boneNames[bone], rotation})
                .IsOk();
    }
}

void AlignBench::Turn(RetargetSide side, StringView bone, const Quatd& rotation) noexcept {
    scene.ready =
        scene.ready &&
        Pose(side).rotations.TryPushBack(RetargetBoneRotation{scene.Intern(bone), rotation}).IsOk();
}

RetargetAlignInput AlignBench::Input(RetargetSide side) noexcept {
    const auto make = [&](RetargetSide one) noexcept {
        RetargetAlignSide made;
        made.skeleton = &Bound(one);
        made.referenceLocal = Skeleton(one).reference.View();
        made.pose = &Pose(one);
        return made;
    };
    RetargetAlignInput input;
    input.align = make(side);
    input.match = make(side == RetargetSide::Source ? RetargetSide::Target : RetargetSide::Source);
    input.pairs = scene.binding->ChainPairs();
    input.side = side;
    return input;
}

bool AlignBench::Align(RetargetAlignMethod method, RetargetSide side,
                       Span<const Name> bones) noexcept {
    issues.Clear();
    auto made = AlignRetargetPose(Input(side), method, bones, scene.names, issues, scene.allocator);
    if (!made || made.Value().name != Pose(side).name) {
        return false;
    }

    Pose(side) = Move(made.Value());
    return true;
}

Array<Transform3d> AlignBench::Stand(RetargetSide side) noexcept {
    TestSkeleton& skeleton = Skeleton(side);
    skeleton.ResetPose();
    Array<Transform3d> reference = skeleton.ComponentOf(skeleton.pose.View());
    const uint32 pelvis = skeleton.Find("pelvis");
    const int32 parent = skeleton.parents[pelvis];
    const Vec3d position = reference[pelvis].translation + Vec3d(Pose(side).pelvisOffset);
    const auto local = reference[static_cast<usize>(parent)].TryInverseTransformPoint(position);
    scene.ready = scene.ready && local.IsOk();
    if (local) {
        skeleton.pose[pelvis].translation = Vec3(local.Value());
    }

    for (const RetargetBoneRotation& row : Pose(side).rotations) {
        for (uint32 bone = 0; bone < skeleton.Count(); ++bone) {
            if (skeleton.boneNames[bone] == row.bone) {
                skeleton.Turn(bone, row.rotation);
            }
        }
    }

    return skeleton.ComponentOf(skeleton.pose.View());
}

bool AlignBench::HasIssue(RetargetAlignIssue::Kind kind, StringView bone,
                          RetargetSide side) noexcept {
    const Name name = bone.IsEmpty() ? Name{} : scene.Intern(bone);
    for (const RetargetAlignIssue& issue : issues) {
        if (issue.kind == kind && issue.side == side && issue.bone == name) {
            return true;
        }
    }

    return false;
}

Quatd AlignBench::RowOf(RetargetSide side, StringView bone) noexcept {
    const Name name = scene.Intern(bone);
    for (const RetargetBoneRotation& row : Pose(side).rotations) {
        if (row.bone == name) {
            return row.rotation;
        }
    }

    return Quatd::Identity();
}

} // namespace rocks::retarget_test
