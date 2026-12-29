#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/StrideWarpGoalStepSettings.h>
#include <PoseRetarget/RetargetGoalStepDefinition.h>

namespace rocks {

// 보폭을 바꾸는 목표 step이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetStrideWarpingOp).
ROCKS_CLASS(DisplayName = "Stride Warp")
class ROCKS_POSERETARGET_API StrideWarpGoalStepDefinition final
    : public RetargetGoalStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit StrideWarpGoalStepDefinition(Allocator& allocator) noexcept
        : RetargetGoalStepDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;
    Result<void> EditChains(RetargetChainEdit& edit) noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") StrideWarpGoalStepSettings settings;
};

} // namespace rocks
