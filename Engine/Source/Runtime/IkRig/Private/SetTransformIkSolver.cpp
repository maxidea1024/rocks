#include "SetTransformIkSolver.h"

#include "IkBinding.h"
#include "IkSettings.h"
#include "IkSettingValues.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {

Result<bool> SetTransformIkSolver::Bind(const IkBindContext& context,
                                        IkBindReport& report) noexcept {
    report = {};
    if (!ik_detail::IsFiniteSetting(settings_)) {
        report = {IkBindIssue::InvalidSetting, {}};
        return Result<bool>::Success(false);
    }

    settings_.positionAlpha = math::Clamp(settings_.positionAlpha, 0.0f, 1.0f);
    settings_.rotationAlpha = math::Clamp(settings_.rotationAlpha, 0.0f, 1.0f);
    settings_.alpha = math::Clamp(settings_.alpha, 0.0f, 1.0f);
    const int32 goal = ik_detail::FindGoal(context, settings_.goal, report);
    const int32 bone = goal < 0 ? -1 : ik_detail::FindMovableBone(context, settings_.bone, report);
    if (bone < 0) {
        return Result<bool>::Success(false);
    }

    goal_ = static_cast<usize>(goal);
    bone_ = static_cast<uint32>(bone);
    return Result<bool>::Success(true);
}

Result<UniquePtr<IkSolverWork>>
SetTransformIkSolver::CreateWork(Allocator& allocator) const noexcept {
    return UniquePtr<IkSolverWork>::TryMake(allocator);
}

Result<UniquePtr<IkSolver>>
SetTransformIkSolver::CloneUnbound(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings_, allocator);
}

IkSolveOutcome SetTransformIkSolver::Solve(const IkSolveInput& input, IkPose& pose,
                                           IkSolverWork&) const noexcept {
    const IkResolvedGoal& goal = input.goals[goal_];
    const double positionAlpha = static_cast<double>(settings_.positionAlpha * settings_.alpha);
    const double rotationAlpha = static_cast<double>(settings_.rotationAlpha * settings_.alpha);
    if (!goal.isEnabled || !pose.IsEvaluated(bone_) ||
        (positionAlpha <= 0.0 && rotationAlpha <= 0.0)) {
        return IkSolveOutcome::Unchanged;
    }

    if (!goal.IsUsable()) {
        return IkSolveOutcome::Rejected;
    }

    Transform3d component = pose.Component(bone_);
    if (positionAlpha > 0.0) {
        component.translation = Lerp(component.translation, goal.position, positionAlpha);
    }

    if (rotationAlpha > 0.0) {
        component.rotation = Slerp(component.rotation, goal.rotation, rotationAlpha);
    }

    const bool moved = settings_.movesChildren ? pose.MoveBone(bone_, component)
                                               : pose.MoveBoneOnly(bone_, component);
    return moved ? IkSolveOutcome::Changed : IkSolveOutcome::Rejected;
}

} // namespace rocks
