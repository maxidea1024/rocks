#include <Core/Move.h>
#include <PoseRetarget/RetargetDrivenSettings.h>
#include <PoseRetarget/RetargetStepCreateContext.h>
#include <PoseRetarget/RetargetStepWork.h>
#include <PoseRetarget/RetargetValidateContext.h>
#include <PoseRetargetTestFixtures/TestLiftGoalStepDefinition.h>

namespace rocks::pose_retarget_fixture {

namespace {

// 리플렉션 구조체가 아닌 설정의 사본이다.
class DrivenHeight final : public RetargetDrivenSettings {
public:
    DrivenHeight(float height, Allocator& allocator) noexcept
        : RetargetDrivenSettings(allocator), first_(height), height_(height) {
    }

    float Height() const noexcept {
        return height_;
    }

protected:
    RetargetDrivenPlace Find(Name chain, StringView field) noexcept override {
        return chain == Name{} && field == "height" ? RetargetDrivenPlace::Of(height_)
                                                    : RetargetDrivenPlace{};
    }

    void Restore() noexcept override {
        height_ = first_;
    }

    bool Prepare() noexcept override {
        return true;
    }

private:
    float first_;
    float height_;
};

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

    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override {
        using Made = Result<UniquePtr<RetargetDrivenSettings>>;
        auto made = UniquePtr<DrivenHeight>::TryMake(allocator, height_, allocator);
        return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
    }

    void Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept override {
        const auto* const driven = static_cast<const DrivenHeight*>(work.DrivenSettings());
        const float height = driven != nullptr ? driven->Height() : height_;
        for (RetargetGoal& goal : frame.goals) {
            if (goal.isEnabled) {
                goal.position.z += static_cast<double>(height);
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

RetargetDrivenFieldList TestLiftGoalStepDefinition::DrivenFields() const noexcept {
    static constexpr StringView Step[] = {"height"};
    return {Step, {}};
}

void TestLiftGoalStepDefinition::Validate(RetargetValidateContext& context) const noexcept {
    context.Check("height", height);
}

} // namespace rocks::pose_retarget_fixture
