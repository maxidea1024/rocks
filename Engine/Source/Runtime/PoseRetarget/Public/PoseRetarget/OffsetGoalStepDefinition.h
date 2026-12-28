#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/OffsetGoalStepSettings.h>
#include <PoseRetarget/RetargetGoalStepDefinition.h>

namespace rocks {

// 목표를 옮기고 돌리는 목표 step이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetOffsetGoalsOp).
ROCKS_CLASS(DisplayName = "Offset Goals")
class ROCKS_POSERETARGET_API OffsetGoalStepDefinition final : public RetargetGoalStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit OffsetGoalStepDefinition(Allocator& allocator) noexcept
        : RetargetGoalStepDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;
    Result<void> EditChains(RetargetChainEdit& edit) noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") OffsetGoalStepSettings settings;
};

} // namespace rocks
