#include "RetargetGoalProbe.h"

#include <Core/Assert.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>

namespace rocks::retarget_test {

namespace {

class GoalProbeWork final : public RetargetStepWork {
public:
    explicit GoalProbeWork(GoalProbeLog& log) noexcept : log_(log) {
    }

    void Forget() noexcept override {
        ++log_.forgets;
    }

private:
    GoalProbeLog& log_;
};

} // namespace

Result<UniquePtr<RetargetGoalStep>> GoalProbe::Make(GoalProbeLog& log,
                                                    Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetGoalStep>>;
    auto made = UniquePtr<GoalProbe>::TryMake(allocator, log);
    return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
}

Result<UniquePtr<RetargetGoalStep>> GoalProbe::CloneUnbound(Allocator& allocator) const noexcept {
    return Make(log_, allocator);
}

Result<bool> GoalProbe::Bind(RetargetGoalBindContext& context) noexcept {
    if (!log_.binds) {
        context.Report(RetargetBindIssue::Kind::InvalidSetting);
    }

    return Result<bool>::Success(log_.binds);
}

Result<UniquePtr<RetargetStepWork>> GoalProbe::CreateWork(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetStepWork>>;
    auto made = UniquePtr<GoalProbeWork>::TryMake(allocator, log_);
    return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
}

bool GoalProbe::MoveBones(RetargetFrame&, RetargetStepWork&) const noexcept {
    ++log_.boneMoves;
    return log_.moves;
}

void GoalProbe::Run(RetargetGoalFrame& frame, RetargetStepWork&) const noexcept {
    ++log_.runs;
    ROCKS_ASSERT(log_.goals == nullptr || log_.goals->Size() >= frame.goals.Size());
    for (usize index = 0; index < frame.goals.Size(); ++index) {
        RetargetGoal& goal = frame.goals[index];
        if (log_.goals != nullptr) {
            (*log_.goals)[index] = goal;
        }

        if (log_.breaksGoals) {
            goal.position.x = platform::PlatformMath::QuietNaN<double>();
        }
    }
}

bool GoalProbe::Finish(RetargetFrame&, Span<const RetargetGoal>, RetargetStepWork&) const noexcept {
    ++log_.finishes;
    return log_.finishSucceeds;
}

} // namespace rocks::retarget_test
