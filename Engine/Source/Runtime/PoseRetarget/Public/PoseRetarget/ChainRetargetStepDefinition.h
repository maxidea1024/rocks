#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/ChainRetargetSettings.h>
#include <PoseRetarget/RetargetStepDefinition.h>

namespace rocks {

// 사슬의 움직임을 옮기는 step이다(Docs/Design/PoseRetarget 3.2절 — UE
// FIKRetargetFKChainsOp).
ROCKS_CLASS(DisplayName = "Chains")
class ROCKS_POSERETARGET_API ChainRetargetStepDefinition final : public RetargetStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit ChainRetargetStepDefinition(Allocator& allocator) noexcept
        : RetargetStepDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<RetargetStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;
    Result<void> EditChains(RetargetChainEdit& edit) noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") ChainRetargetSettings settings;
};

} // namespace rocks
