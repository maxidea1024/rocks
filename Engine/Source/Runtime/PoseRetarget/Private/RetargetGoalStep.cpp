#include <PoseRetarget/RetargetGoalStep.h>

namespace rocks {

Result<UniquePtr<RetargetStepWork>>
RetargetGoalStep::CreateWork(Allocator& allocator) const noexcept {
    return UniquePtr<RetargetStepWork>::TryMake(allocator);
}

bool RetargetGoalStep::MoveBones(RetargetFrame&, RetargetStepWork&) const noexcept {
    return true;
}

void RetargetGoalStep::Run(RetargetGoalFrame&, RetargetStepWork&) const noexcept {
}

} // namespace rocks
