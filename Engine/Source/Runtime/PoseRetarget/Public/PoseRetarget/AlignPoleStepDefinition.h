#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/AlignPoleStepSettings.h>
#include <PoseRetarget/RetargetStepDefinition.h>

namespace rocks {

// 무릎과 팔꿈치의 방향을 맞추는 step이다(Docs/Design/PoseRetarget 4.3절 — UE
// FIKRetargetAlignPoleVectorOp).
ROCKS_CLASS(DisplayName = "Align Poles")
class ROCKS_POSERETARGET_API AlignPoleStepDefinition final : public RetargetStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit AlignPoleStepDefinition(Allocator& allocator) noexcept
        : RetargetStepDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<RetargetStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;
    Result<void> EditChains(RetargetChainEdit& edit) noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") AlignPoleStepSettings settings;
};

} // namespace rocks
