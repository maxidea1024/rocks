#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/FloorGoalStepSettings.h>
#include <PoseRetarget/RetargetGoalStepDefinition.h>

namespace rocks {

// 발이 바닥을 뚫지 않게 하는 목표 step이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetFloorConstraintOp).
ROCKS_CLASS(DisplayName = "Floor")
class ROCKS_POSERETARGET_API FloorGoalStepDefinition final : public RetargetGoalStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit FloorGoalStepDefinition(Allocator& allocator) noexcept
        : RetargetGoalStepDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;
    Result<void> EditChains(RetargetChainEdit& edit) noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") FloorGoalStepSettings settings;
};

} // namespace rocks
