#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/FilterBoneSettings.h>
#include <PoseRetarget/RetargetStepDefinition.h>

namespace rocks {

// 본의 회전을 부드럽게 하는 step이다(Docs/Design/PoseRetarget 4.3절 — UE
// FIKRetargetFilterBoneOp).
ROCKS_CLASS(DisplayName = "Filter Bones")
class ROCKS_POSERETARGET_API FilterBoneStepDefinition final : public RetargetStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit FilterBoneStepDefinition(Allocator& allocator) noexcept
        : RetargetStepDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<RetargetStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Settings") FilterBoneSettings settings;
};

} // namespace rocks
