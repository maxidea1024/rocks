#pragma once

#include <Meta/Annotations.h>
#include <PoseRetarget/RetargetGoalStepDefinition.h>
#include <PoseRetargetTestFixtures/TestStepCreation.h>

namespace rocks::pose_retarget_fixture {

// 모든 목표를 위로 height만큼 올리는 목표 step이다.
ROCKS_CLASS()
class ROCKS_POSERETARGETTESTFIXTURES_API TestLiftGoalStepDefinition final
    : public RetargetGoalStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit TestLiftGoalStepDefinition(Allocator& allocator) noexcept
        : RetargetGoalStepDefinition(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Lift", Units = "Centimeters") float height = 10.0f;
    ROCKS_PROPERTY(Edit, Category = "Lift") TestStepCreation creation = TestStepCreation::Works;
};

} // namespace rocks::pose_retarget_fixture
