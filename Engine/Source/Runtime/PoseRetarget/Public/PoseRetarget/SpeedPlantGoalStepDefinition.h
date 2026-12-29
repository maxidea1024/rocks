#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/SpeedPlantGoalStepSettings.h>
#include <PoseRetarget/RetargetGoalStepDefinition.h>

namespace rocks {

// 느린 발을 땅에 붙이는 목표 step이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetSpeedPlantingOp).
ROCKS_CLASS(DisplayName = "Speed Plant")
class ROCKS_POSERETARGET_API SpeedPlantGoalStepDefinition final
    : public RetargetGoalStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit SpeedPlantGoalStepDefinition(Allocator& allocator) noexcept
        : RetargetGoalStepDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;
    Result<void> EditChains(RetargetChainEdit& edit) noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") SpeedPlantGoalStepSettings settings;
};

} // namespace rocks
