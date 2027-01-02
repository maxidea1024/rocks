#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/AdditivePoseSettings.h>
#include <PoseRetarget/RetargetStepDefinition.h>

namespace rocks {

// 적어 둔 pose의 차이를 더하는 step이다(Docs/Design/PoseRetarget 4.3절 — UE
// FIKRetargetAdditivePoseOp).
ROCKS_CLASS(DisplayName = "Additive Pose")
class ROCKS_POSERETARGET_API AdditivePoseStepDefinition final : public RetargetStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit AdditivePoseStepDefinition(Allocator& allocator) noexcept
        : RetargetStepDefinition(allocator) {
    }

    Result<UniquePtr<RetargetStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;
    RetargetPoseField TargetPoseField() noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") AdditivePoseSettings settings;
};

} // namespace rocks
