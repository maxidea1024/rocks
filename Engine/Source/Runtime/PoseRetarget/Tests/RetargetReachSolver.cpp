#include "RetargetReachSolver.h"

#include <Core/Assert.h>
#include <Core/Move.h>

namespace rocks::retarget_test {

namespace {

class ReachWork final : public IkSolverWork {
public:
    explicit ReachWork(ReachLog& log) noexcept : log_(log) {
    }

    void Forget() noexcept override {
        ++log_.forgets;
        isHolding = false;
    }

    bool isHolding = false;
    Vec3d held[ReachSolver::MaxGoals]{};

private:
    ReachLog& log_;
};

} // namespace

Result<bool> ReachSolver::Bind(const IkBindContext& context, IkBindReport& report) noexcept {
    ROCKS_ASSERT(context.goals.Size() <= MaxGoals);
    report = {};
    if (!log_.binds) {
        report.issue = IkBindIssue::ChainTooShort;
        return Result<bool>::Success(false);
    }

    for (usize index = 0; index < context.goals.Size(); ++index) {
        bones_[index] = context.goals[index].bone;
    }

    log_.referencePelvis = context.hierarchy.ReferenceComponent(1).translation;
    return Result<bool>::Success(true);
}

Result<UniquePtr<IkSolverWork>> ReachSolver::CreateWork(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<IkSolverWork>>;
    auto made = UniquePtr<ReachWork>::TryMake(allocator, log_);
    return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
}

Result<UniquePtr<IkSolver>> ReachSolver::CloneUnbound(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<IkSolver>>;
    auto made = UniquePtr<ReachSolver>::TryMake(allocator, log_);
    return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
}

IkSolveOutcome ReachSolver::Solve(const IkSolveInput& input, IkPose& pose,
                                  IkSolverWork& work) const noexcept {
    ++log_.solves;
    log_.enabledGoals = 0;
    log_.updatesMemory = input.updatesMemory;
    if (log_.rejects) {
        return IkSolveOutcome::Rejected;
    }

    ReachWork& own = static_cast<ReachWork&>(work);
    for (usize index = 0; index < input.goals.Size() && !own.isHolding; ++index) {
        own.held[index] = input.goals[index].position;
    }

    own.isHolding = log_.holds;
    bool isMoved = true;
    for (usize index = 0; index < input.goals.Size(); ++index) {
        const IkResolvedGoal& goal = input.goals[index];
        if (!goal.isEnabled) {
            continue;
        }

        ++log_.enabledGoals;
        isMoved = pose.MoveBone(bones_[index], Transform3d(goal.rotation, own.held[index],
                                                           pose.Component(bones_[index]).scale)) &&
                  isMoved;
    }

    return isMoved ? IkSolveOutcome::Changed : IkSolveOutcome::Rejected;
}

} // namespace rocks::retarget_test
