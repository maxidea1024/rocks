#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/PelvisRetargetSettings.h>
#include <PoseRetarget/RetargetStepDefinition.h>

namespace rocks {

// 골반을 옮기는 step이다(Docs/Design/PoseRetarget 3.1절 — UE
// FIKRetargetPelvisMotionOp).
ROCKS_CLASS(DisplayName = "Pelvis")
class ROCKS_POSERETARGET_API PelvisRetargetStepDefinition final : public RetargetStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit PelvisRetargetStepDefinition(Allocator& allocator) noexcept
        : RetargetStepDefinition(allocator) {
    }

    Result<UniquePtr<RetargetStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") PelvisRetargetSettings settings;
};

} // namespace rocks
