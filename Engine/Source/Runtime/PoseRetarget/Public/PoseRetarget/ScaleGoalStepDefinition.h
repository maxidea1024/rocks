#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/ScaleGoalStepSettings.h>
#include <PoseRetarget/RetargetGoalStepDefinition.h>

namespace rocks {

// 목표의 자리에 곱하는 목표 step이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetScaleGoalsOp).
ROCKS_CLASS(DisplayName = "Scale Goals")
class ROCKS_POSERETARGET_API ScaleGoalStepDefinition final : public RetargetGoalStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit ScaleGoalStepDefinition(Allocator& allocator) noexcept
        : RetargetGoalStepDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;
    Result<void> EditChains(RetargetChainEdit& edit) noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") ScaleGoalStepSettings settings;
};

} // namespace rocks
