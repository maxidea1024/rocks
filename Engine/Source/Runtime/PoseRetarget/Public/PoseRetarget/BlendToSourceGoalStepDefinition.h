#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/BlendToSourceGoalStepSettings.h>
#include <PoseRetarget/RetargetGoalStepDefinition.h>

namespace rocks {

// 목표를 원본의 자리로 섞는 목표 step이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetBlendToSourceOp).
ROCKS_CLASS(DisplayName = "Blend To Source")
class ROCKS_POSERETARGET_API BlendToSourceGoalStepDefinition final
    : public RetargetGoalStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit BlendToSourceGoalStepDefinition(Allocator& allocator) noexcept
        : RetargetGoalStepDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;
    Result<void> EditChains(RetargetChainEdit& edit) noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") BlendToSourceGoalStepSettings settings;
};

} // namespace rocks
