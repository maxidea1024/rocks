#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PoseRetarget/RetargetSkeleton.h>

namespace rocks {

namespace {

using SkeletonIssue = RetargetBindIssue::Kind;

constexpr float MinimumSourceScale = 0.01f;
// 넘으면 본의 자리가 float를 넘을 수 있다.
constexpr float MaximumSourceScale = 10000.0f;

Result<void> AddSkeletonIssue(Array<RetargetBindIssue>& issues, SkeletonIssue kind,
                              RetargetSide side, Name name) noexcept {
    RetargetBindIssue issue;
    issue.kind = kind;
    issue.side = side;
    issue.name = name;
    return issues.TryPushBack(issue);
}

// 부모부터 이어 bone의 component 변환을 구한다. O(깊이).
Transform3d ComponentOf(Span<const Transform3f> local, Span<const int32> parents,
                        uint32 bone) noexcept {
    Transform3d component = local[bone].ToTransform3d();
    for (int32 at = parents[bone]; at >= 0; at = parents[static_cast<usize>(at)]) {
        component = Transform3d::MultiplyDiscardShear(
            component, local[static_cast<usize>(at)].ToTransform3d());
    }

    return component;
}

} // namespace

RetargetSkeleton::RetargetSkeleton(Allocator& allocator) noexcept
    : hierarchy_(allocator), poseLocal_(allocator), chains_(allocator) {
}

Result<void> RetargetSkeleton::Build(const IkHierarchyInput& input, const RetargetRig& rig,
                                     const RetargetSourceScale& scale, RetargetSide side,
                                     Array<RetargetBindIssue>& issues) noexcept {
    pelvisBone_ = rig.pelvisBone;
    rootBone_ = rig.rootBone;
    if (auto built = BuildPose(input, rig.pose, scale, side, issues); !built) {
        return built;
    }

    for (const IkRigChain& chain : rig.chains) {
        if (auto added = AddChain(chain, side, issues); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> RetargetSkeleton::BuildPose(const IkHierarchyInput& input, const RetargetPose& pose,
                                         const RetargetSourceScale& scale, RetargetSide side,
                                         Array<RetargetBindIssue>& issues) noexcept {
    // 먼저 메시의 기준 pose로 뼈대를 검사하고 본을 찾는다.
    if (auto built = hierarchy_.Build(input); !built) {
        return built;
    }

    if (auto copied = poseLocal_.TryAppend(input.referenceLocal); !copied) {
        return copied;
    }

    const int32 pelvis = hierarchy_.FindBone(pelvisBone_);
    if (!pose.pelvisOffset.IsFinite()) {
        if (auto added = AddSkeletonIssue(issues, SkeletonIssue::InvalidSetting, side, pelvisBone_);
            !added) {
            return added;
        }
    } else if (pelvis >= 0) {
        const uint32 bone = static_cast<uint32>(pelvis);
        const int32 parent = input.parents[bone];
        Vec3d position = hierarchy_.ReferenceComponent(bone).translation + Vec3d(pose.pelvisOffset);
        if (parent >= 0) {
            const Transform3d parentComponent =
                ComponentOf(input.referenceLocal, input.parents, static_cast<uint32>(parent));
            // 부모의 크기에 0이 있으면 옮길 수 없어 그대로 둔다.
            auto local = parentComponent.TryInverseTransformPoint(position);
            position = local ? local.Value() : Vec3d(poseLocal_[bone].translation);
        }

        poseLocal_[bone].translation = Vec3(position);
    }

    for (const RetargetBoneRotation& turned : pose.rotations) {
        const int32 bone = hierarchy_.FindBone(turned.bone);
        if (bone < 0) {
            continue;
        }

        auto rotation = turned.rotation.TryNormalize();
        if (!rotation) {
            if (auto added =
                    AddSkeletonIssue(issues, SkeletonIssue::InvalidSetting, side, turned.bone);
                !added) {
                return added;
            }

            continue;
        }

        const Transform3f& reference = input.referenceLocal[static_cast<usize>(bone)];
        poseLocal_[static_cast<usize>(bone)].rotation =
            Quat(Quatd(reference.rotation) * rotation.Value());
    }

    if (auto scaled = ScalePose(input, scale, side, issues); !scaled) {
        return scaled;
    }

    IkHierarchyInput posed = input;
    posed.referenceLocal = poseLocal_.View();
    return hierarchy_.Build(posed);
}

Result<void> RetargetSkeleton::ScalePose(const IkHierarchyInput& input,
                                         const RetargetSourceScale& scale, RetargetSide side,
                                         Array<RetargetBindIssue>& issues) noexcept {
    if (scale.scale == 1.0f) {
        return Result<void>::Success();
    }

    if (!math::IsFinite(scale.scale)) {
        return AddSkeletonIssue(issues, SkeletonIssue::InvalidSetting, side, {});
    }

    RetargetPoseScale made;
    if (scale.pivot == RetargetScalePivot::Bone) {
        const Name name = scale.pivotBone != Name{} ? scale.pivotBone : rootBone_;
        made.pivotBone = hierarchy_.FindBone(name);
        if (made.pivotBone < 0) {
            return AddSkeletonIssue(issues, SkeletonIssue::MissingBone, side, name);
        }

        made.isPivotOnFloor = scale.isPivotOnFloor;
        made.restPivot = made.PivotAt(
            ComponentOf(poseLocal_.View(), input.parents, static_cast<uint32>(made.pivotBone))
                .translation);
    }

    made.factor =
        static_cast<double>(math::Clamp(scale.scale, MinimumSourceScale, MaximumSourceScale));
    for (usize bone = 0; bone < poseLocal_.Size(); ++bone) {
        // 부모에서 본까지의 거리를 모두 바꾸면 component 자리도 같은 만큼 바뀐다.
        const Vec3d local = Vec3d(poseLocal_[bone].translation);
        poseLocal_[bone].translation =
            Vec3(input.parents[bone] < 0 ? made.Scale(local, made.restPivot) : local * made.factor);
    }

    poseScale_ = made;
    return Result<void>::Success();
}

Result<void> RetargetSkeleton::AddChain(const IkRigChain& chain, RetargetSide side,
                                        Array<RetargetBindIssue>& issues) noexcept {
    const int32 start = hierarchy_.FindBone(chain.startBone);
    const int32 end = hierarchy_.FindBone(chain.endBone);
    if (start < 0 || end < 0) {
        return AddSkeletonIssue(issues, SkeletonIssue::MissingBone, side,
                                start < 0 ? chain.startBone : chain.endBone);
    }

    const uint32 first = static_cast<uint32>(start);
    const uint32 last = static_cast<uint32>(end);
    if (!hierarchy_.IsAncestorOrSelf(first, last)) {
        return AddSkeletonIssue(issues, SkeletonIssue::NotAnAncestor, side, chain.name);
    }

    // 가상 본은 늘 뒤에 있으므로, 사슬에 있으면 끝 본도 가상 본이다.
    if (side == RetargetSide::Target && hierarchy_.IsVirtual(last)) {
        return AddSkeletonIssue(issues, SkeletonIssue::VirtualBone, side, chain.endBone);
    }

    RetargetChain made(chains_.GetAllocator());
    if (auto built = made.Build(hierarchy_, chain, first, last); !built) {
        return built;
    }

    return chains_.TryPushBack(Move(made));
}

int32 RetargetSkeleton::FindChain(Name name) const noexcept {
    for (usize index = 0; index < chains_.Size() && name != Name{}; ++index) {
        if (chains_[index].ChainName() == name) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

} // namespace rocks
