#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/RetargetStepDefinition.h>
#include <PoseRetargetTestFixtures/TestLiftSettings.h>
#include <PoseRetargetTestFixtures/TestStepCreation.h>

namespace rocks::pose_retarget_fixture {

// 게임이 만드는 것과 같은 방식으로 만든 step이다. bone을 위로 height만큼 settings.count번 올리고
// settings.offset과 앞으로 settings.range.minimum만큼 옮긴다.
ROCKS_CLASS()
class ROCKS_POSERETARGETTESTFIXTURES_API TestLiftStepDefinition final
    : public RetargetStepDefinition {
    ROCKS_GENERATED_BODY()

public:
    explicit TestLiftStepDefinition(Allocator& allocator) noexcept
        : RetargetStepDefinition(allocator), settings(allocator) {
    }

    Result<UniquePtr<RetargetStep>>
    CreateStep(RetargetStepCreateContext& context) const noexcept override;
    void Validate(RetargetValidateContext& context) const noexcept override;
    RetargetDrivenFieldList DrivenFields() const noexcept override;
    Result<void> EditChains(RetargetChainEdit& edit) noexcept override;
    RetargetPoseField TargetPoseField() noexcept override;

    ROCKS_PROPERTY(Edit, Category = "Lift") Name bone;
    ROCKS_PROPERTY(Edit, Category = "Lift", Units = "Centimeters") float height = 10.0f;
    ROCKS_PROPERTY(Edit, Category = "Lift") TestStepCreation creation = TestStepCreation::Works;
    ROCKS_PROPERTY(Edit, Category = "Lift") TestLiftSettings settings;
};

} // namespace rocks::pose_retarget_fixture
