#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/ChainGoalStepSettings.h>
#include <PoseRetarget/RetargetGoalStepDefinition.h>

namespace rocks {

// 사슬에서 목표를 다시 만드는 목표 step이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetIKChainsOp).
ROCKS_CLASS(DisplayName = "Goals From Chains")
class ROCKS_POSERETARGET_API ChainGoalStepDefinition final : public RetargetGoalStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit ChainGoalStepDefinition(Allocator& allocator) noexcept
        : RetargetGoalStepDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;
    Result<void> EditChains(RetargetChainEdit& edit) noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") ChainGoalStepSettings settings;
};

} // namespace rocks
