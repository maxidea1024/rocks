#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/CopySourcePoseSettings.h>
#include <PoseRetarget/RetargetStepDefinition.h>

namespace rocks {

// 이름이 같은 본에 원본의 pose를 복사하는 step이다(Docs/Design/PoseRetarget 4.3절 — UE
// FIKRetargetCopyBasePoseOp).
ROCKS_CLASS(DisplayName = "Copy Source Pose")
class ROCKS_POSERETARGET_API CopySourcePoseStepDefinition final : public RetargetStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit CopySourcePoseStepDefinition(Allocator& allocator) noexcept
        : RetargetStepDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<RetargetStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") CopySourcePoseSettings settings;
};

} // namespace rocks
