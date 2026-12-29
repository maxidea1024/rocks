#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/AdditivePoseSettings.h>
#include <PoseRetarget/RetargetPose.h>
#include <PoseRetarget/RetargetStep.h>

namespace rocks {

// 적어 둔 pose의 차이를 결과에 더한다(Docs/Design/PoseRetarget 4.3절 — UE
// FIKRetargetAdditivePoseOp).
class ROCKS_POSERETARGET_API AdditivePoseStep final : public RetargetStep {
public:
    // pose는 settings.pose가 가리키는 것이다. 이름은 다시 찾지 않는다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetStep>> Make(const AdditivePoseSettings& settings,
                                                const RetargetPose& pose,
                                                Allocator& allocator) noexcept;

    explicit AdditivePoseStep(Allocator& allocator) noexcept : pose_(allocator), bones_(allocator) {
    }

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetBindContext& context) noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    struct Bone {
        uint32 bone = 0;
        // 본의 축으로 더 돌리는 회전이다.
        Quatd rotation = Quatd::Identity();
    };

    AdditivePoseSettings settings_;
    RetargetPose pose_;
    // 부모가 자식보다 앞이고, 같은 본은 하나다.
    Array<Bone> bones_;
    // pose_.pelvisOffset만큼 옮기는 골반이다. 옮기지 않으면 −1이다.
    int32 pelvis_ = -1;
};

} // namespace rocks
