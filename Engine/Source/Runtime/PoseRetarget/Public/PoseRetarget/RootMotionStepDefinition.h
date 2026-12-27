#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/RootMotionStepSettings.h>
#include <PoseRetarget/RetargetStepDefinition.h>

namespace rocks {

// 대상의 루트를 정하는 step이다(Docs/Design/PoseRetarget 4.4절 — UE
// FIKRetargetRootMotionOp).
ROCKS_CLASS(DisplayName = "Root Motion")
class ROCKS_POSERETARGET_API RootMotionStepDefinition final : public RetargetStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit RootMotionStepDefinition(Allocator& allocator) noexcept
        : RetargetStepDefinition(allocator) {
    }

    Result<UniquePtr<RetargetStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") RootMotionStepSettings settings;
};

} // namespace rocks
