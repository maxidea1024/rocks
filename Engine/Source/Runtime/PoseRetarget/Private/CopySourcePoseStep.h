#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/CopySourcePoseSettings.h>
#include <PoseRetarget/RetargetStep.h>

namespace rocks {

// 이름이 같은 본에 원본의 pose를 그대로 복사한다(Docs/Design/PoseRetarget 4.3절 — UE
// FIKRetargetCopyBasePoseOp).
class ROCKS_POSERETARGET_API CopySourcePoseStep final : public RetargetStep {
public:
    // settings를 복사한 step이다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetStep>> Make(const CopySourcePoseSettings& settings,
                                                Allocator& allocator) noexcept;

    explicit CopySourcePoseStep(Allocator& allocator) noexcept
        : settings_(allocator), bones_(allocator), branches_(allocator) {
    }

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetBindContext& context) noexcept override;
    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override;
    bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    // 옮길 대상 본 하나다.
    struct Bone {
        uint32 target = 0;
        // 같은 가지에서 부모의 번호다. 가지의 첫 본이면 −1이다.
        int32 parent = -1;
        // 이름이 같은 원본 본이다. 없으면 −1이고 지금 local로 부모를 따라간다.
        int32 source = -1;
        // 원본에도 있는 가장 가까운 조상이다. 없으면 −1이고 두 메시의 원점에서 잰다.
        int32 anchor = -1;
        // 같은 가지에서 anchor의 번호다. 가지에 없으면 −1이다.
        int32 anchorInBranch = -1;
        // anchor와 이름이 같은 원본 본이다.
        int32 sourceAnchor = -1;
    };

    // bones_에서 이어진 한 가지다. 부모가 자식보다 앞이다.
    struct Branch {
        usize first = 0;
        usize count = 0;
    };

    // bones_의 first부터에서 target을 옮기는 것의 번호다(first에서 센다). 없으면 −1이다.
    int32 FindInBranch(usize first, int32 target) const noexcept;
    // start와 그 아래의 본을 한 가지로 담는다. 복사할 본이 없으면 담지 않는다.
    Result<void> AddBranch(const RetargetBindContext& context, uint32 start,
                           const Array<uint32>& excluded) noexcept;

    CopySourcePoseSettings settings_;
    Array<Bone> bones_;
    Array<Branch> branches_;
};

} // namespace rocks
