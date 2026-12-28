#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/WeaponGoalStepSettings.h>
#include <PoseRetarget/RetargetGoalStepDefinition.h>

namespace rocks {

// 두 손의 목표를 무기에 맞추는 목표 step이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetWeaponGoalOp).
ROCKS_CLASS(DisplayName = "Weapon")
class ROCKS_POSERETARGET_API WeaponGoalStepDefinition final : public RetargetGoalStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit WeaponGoalStepDefinition(Allocator& allocator) noexcept
        : RetargetGoalStepDefinition(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;
    Result<void> EditChains(RetargetChainEdit& edit) noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") WeaponGoalStepSettings settings;
};

} // namespace rocks
