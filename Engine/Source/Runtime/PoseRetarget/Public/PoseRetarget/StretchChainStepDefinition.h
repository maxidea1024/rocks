#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/StretchChainStepSettings.h>
#include <PoseRetarget/RetargetStepDefinition.h>

namespace rocks {

// 사슬을 늘이는 step이다(Docs/Design/PoseRetarget 4.3절 — UE
// FIKRetargetStretchChainOp).
ROCKS_CLASS(DisplayName = "Stretch Chains")
class ROCKS_POSERETARGET_API StretchChainStepDefinition final : public RetargetStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit StretchChainStepDefinition(Allocator& allocator) noexcept
        : RetargetStepDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<RetargetStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;
    Result<void> EditChains(RetargetChainEdit& edit) noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") StretchChainStepSettings settings;
};

} // namespace rocks
