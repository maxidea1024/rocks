#include <Core/Move.h>
#include <PoseRetarget/RetargetStepCreateContext.h>
#include <PoseRetarget/RetargetValidateContext.h>
#include <PoseRetargetTestFixtures/TestLiftGoalStepDefinition.h>

namespace rocks::pose_retarget_fixture {

namespace {

class TestLiftGoalStep final : public RetargetGoalStep {
public:
    explicit TestLiftGoalStep(float height) noexcept : height_(height) {
    }

    static Result<UniquePtr<RetargetGoalStep>> Make(float height, Allocator& allocator) noexcept {
        using Made = Result<UniquePtr<RetargetGoalStep>>;
        auto made = UniquePtr<TestLiftGoalStep>::TryMake(allocator, height);
        return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
    }

    Result<UniquePtr<RetargetGoalStep>> CloneUnbound(Allocator& allocator) const noexcept override {
        return Make(height_, allocator);
    }

    Result<bool> Bind(RetargetGoalBindContext&) noexcept override {
        return Result<bool>::Success(true);
    }

    void Run(RetargetGoalFrame& frame, RetargetStepWork&) const noexcept override {
        for (RetargetGoal& goal : frame.goals) {
            if (goal.isEnabled) {
                goal.position.z += static_cast<double>(height_);
            }
        }
    }

private:
    float height_ = 0.0f;
};

} // namespace

Result<UniquePtr<RetargetGoalStep>>
TestLiftGoalStepDefinition::CreateStep(RetargetStepCreateContext& context) const noexcept {
    switch (creation) {
    case TestStepCreation::Works:
        return TestLiftGoalStep::Make(height, context.GetAllocator());
    case TestStepCreation::Fails:
        return Result<UniquePtr<RetargetGoalStep>>::Failure(ErrorCode::Unsupported);
    case TestStepCreation::GivesNothing:
        break;
    }

    return Result<UniquePtr<RetargetGoalStep>>::Success(UniquePtr<RetargetGoalStep>());
}

void TestLiftGoalStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("height", height);
}

} // namespace rocks::pose_retarget_fixture
