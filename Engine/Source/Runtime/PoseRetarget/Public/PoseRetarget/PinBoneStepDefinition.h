#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/PinBoneSettings.h>
#include <PoseRetarget/RetargetStepDefinition.h>

namespace rocks {

// 본을 다른 본에 맞추는 step이다(Docs/Design/PoseRetarget 4.3절 — UE
// FIKRetargetPinBoneOp).
ROCKS_CLASS(DisplayName = "Pin Bones")
class ROCKS_POSERETARGET_API PinBoneStepDefinition final : public RetargetStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit PinBoneStepDefinition(Allocator& allocator) noexcept
        : RetargetStepDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<RetargetStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") PinBoneSettings settings;
};

} // namespace rocks
