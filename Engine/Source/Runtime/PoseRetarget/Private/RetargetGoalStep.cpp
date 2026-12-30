#include <PoseRetarget/RetargetGoalStep.h>

namespace rocks {

Result<UniquePtr<RetargetStepWork>>
RetargetGoalStep::CreateWork(Allocator& allocator) const noexcept {
    return UniquePtr<RetargetStepWork>::TryMake(allocator);
}

Result<UniquePtr<RetargetDrivenSettings>>
RetargetGoalStep::CreateDrivenSettings(Allocator&) const noexcept {
    return Result<UniquePtr<RetargetDrivenSettings>>::Success({});
}

bool RetargetGoalStep::MoveBones(RetargetFrame&, RetargetStepWork&) const noexcept {
    return true;
}

void RetargetGoalStep::Run(RetargetGoalFrame&, RetargetStepWork&) const noexcept {
}

bool RetargetGoalStep::Finish(RetargetFrame&, Span<const RetargetGoal>,
                              RetargetStepWork&) const noexcept {
    return true;
}

void RetargetGoalStep::Describe(const RetargetStepWork&,
                                Span<RetargetRunInfo::Goal>) const noexcept {
}

} // namespace rocks
