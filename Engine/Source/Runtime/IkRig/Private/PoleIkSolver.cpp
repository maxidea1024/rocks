#include "PoleIkSolver.h"

#include "IkBinding.h"
#include "IkChainWork.h"
#include "IkSettings.h"
#include "IkSettingValues.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <IkRig/IkMath.h>

namespace rocks {

namespace {

constexpr usize MinimumPoleBones = 3;

} // namespace

Result<bool> PoleIkSolver::Bind(const IkBindContext& context, IkBindReport& report) noexcept {
    report = {};
    if (!ik_detail::IsFiniteSetting(settings_)) {
        report = {IkBindIssue::InvalidSetting, {}};
        return Result<bool>::Success(false);
    }

    settings_.alpha = math::Clamp(settings_.alpha, 0.0f, 1.0f);
    const int32 goal = ik_detail::FindGoal(context, settings_.goal, report);
    if (goal < 0) {
        return Result<bool>::Success(false);
    }

    goal_ = static_cast<usize>(goal);
    return ik_detail::GatherChain(context, settings_.startBone, settings_.endBone, MinimumPoleBones,
                                  chain_, report);
}

Result<UniquePtr<IkSolverWork>> PoleIkSolver::CreateWork(Allocator& allocator) const noexcept {
    auto work = UniquePtr<IkChainWork>::TryMake(allocator, allocator);
    if (!work) {
        return Result<UniquePtr<IkSolverWork>>::Failure(work.Error());
    }

    if (auto reserved = work.Value()->Reserve(chain_.Size()); !reserved) {
        return Result<UniquePtr<IkSolverWork>>::Failure(reserved.Error());
    }

    return Result<UniquePtr<IkSolverWork>>::Success(Move(work.Value()));
}

Result<UniquePtr<IkSolver>> PoleIkSolver::CloneUnbound(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings_, allocator);
}

IkSolveOutcome PoleIkSolver::Solve(const IkSolveInput& input, IkPose& pose,
                                   IkSolverWork& work) const noexcept {
    const IkResolvedGoal& goal = input.goals[goal_];
    if (!goal.isEnabled || settings_.alpha <= 0.0f || !pose.IsEvaluated(chain_.View().Last())) {
        return IkSolveOutcome::Unchanged;
    }

    if (!goal.IsUsable()) {
        return IkSolveOutcome::Rejected;
    }

    IkChainWork& chain = static_cast<IkChainWork&>(work);
    chain.Read(pose, chain_.View());
    const Vec3d start = chain.positions[0];
    const Vec3d end = chain.positions.View().Last();
    const Quatd endRotation = chain.rotations.View().Last();
    const Vec3d axis = ik_math::SafeNormal(end - start);
    if (axis == Vec3d::Zero()) {
        return IkSolveOutcome::Unchanged;
    }

    // 방향으로 재므로 거리가 멀어도 선에 가까우면 각을 정하지 않는다.
    const double angle = ik_math::AngleAround(axis, ik_math::SafeNormal(chain.positions[1] - start),
                                              ik_math::SafeNormal(goal.position - start)) *
                         static_cast<double>(settings_.alpha);
    if (angle == 0.0) {
        return IkSolveOutcome::Unchanged;
    }

    chain.Rotate(Quatd::FromUnitAxisAngle(axis, angle));
    chain.positions.View().Last() = end;
    chain.rotations.View().Last() = endRotation;
    return pose.MoveBones(chain_.View(), chain.positions.View(), chain.rotations.View())
               ? IkSolveOutcome::Changed
               : IkSolveOutcome::Rejected;
}

} // namespace rocks
