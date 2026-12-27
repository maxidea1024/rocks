#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRig/IkHierarchy.h>
#include <IkRig/IkHierarchyInput.h>
#include <PoseRetarget/RetargetBindIssue.h>
#include <PoseRetarget/RetargetChain.h>
#include <PoseRetarget/RetargetPoseScale.h>
#include <PoseRetarget/RetargetRig.h>
#include <PoseRetarget/RetargetSide.h>
#include <PoseRetarget/RetargetSourceScale.h>

namespace rocks {

// 한쪽 메시의 뼈대에 rig를 푼 것이다(Docs/Design/PoseRetarget 2.2절, 2.3절 — UE
// FRetargetSkeleton). 만든 뒤에는 바꾸지 않는다.
class ROCKS_POSERETARGET_API RetargetSkeleton {
public:
    explicit RetargetSkeleton(Allocator& allocator) noexcept;

    // 뼈대를 복사하고 리타깃 pose와 사슬을 푼다. 풀지 못한 사슬은 빼고 까닭을 issues 끝에 적는다.
    // scale은 리타깃 pose의 크기를 바꾼다(4.4절). 원본에만 준다. 한 번만 부른다. 오류: 뼈대가
    // 잘못이면 InvalidArgument(IkHierarchy::Build). OutOfMemory.
    Result<void> Build(const IkHierarchyInput& input, const RetargetRig& rig,
                       const RetargetSourceScale& scale, RetargetSide side,
                       Array<RetargetBindIssue>& issues) noexcept;

    // 기준 pose(ReferenceComponent)는 메시의 것이 아니라 리타깃 pose다.
    const IkHierarchy& Hierarchy() const noexcept {
        return hierarchy_;
    }

    // 리타깃 pose의 local 변환이다. 크기는 메시 기준 pose의 것이다.
    Span<const Transform3f> PoseLocal() const noexcept {
        return poseLocal_.View();
    }

    const Transform3d& PoseComponent(uint32 bone) const noexcept {
        return hierarchy_.ReferenceComponent(bone);
    }

    // 매 프레임의 pose에도 줄 크기다. 리타깃 pose에는 이미 들어 있다.
    const RetargetPoseScale& PoseScale() const noexcept {
        return poseScale_;
    }

    // rig의 골반과 루트 본의 이름이다. 메시에 없을 수 있다.
    Name PelvisBone() const noexcept {
        return pelvisBone_;
    }

    Name RootBone() const noexcept {
        return rootBone_;
    }

    // 풀린 사슬이다. 차례는 rig에 적은 차례다.
    Span<const RetargetChain> Chains() const noexcept {
        return chains_.View();
    }

    // Chains의 번호다. 없거나 빈 이름이면 −1이다.
    int32 FindChain(Name name) const noexcept;

private:
    Result<void> BuildPose(const IkHierarchyInput& input, const RetargetPose& pose,
                           const RetargetSourceScale& scale, RetargetSide side,
                           Array<RetargetBindIssue>& issues) noexcept;
    // 크기 설정을 연결하고 poseLocal_에 준다.
    Result<void> ScalePose(const IkHierarchyInput& input, const RetargetSourceScale& scale,
                           RetargetSide side, Array<RetargetBindIssue>& issues) noexcept;
    Result<void> AddChain(const IkRigChain& chain, RetargetSide side,
                          Array<RetargetBindIssue>& issues) noexcept;

    IkHierarchy hierarchy_;
    Array<Transform3f> poseLocal_;
    Array<RetargetChain> chains_;
    RetargetPoseScale poseScale_;
    Name pelvisBone_;
    Name rootBone_;
};

} // namespace rocks
