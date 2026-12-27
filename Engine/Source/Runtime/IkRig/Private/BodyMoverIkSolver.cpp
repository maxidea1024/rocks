#include "BodyMoverIkSolver.h"

#include "IkBinding.h"
#include "IkMath.h"
#include "IkPointFit.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>

namespace rocks {

namespace {

constexpr float MaximumBodyInfluence = 10.0f;

// 목표의 본이 있던 자리와 갈 자리다.
class BodyMoverIkWork final : public IkSolverWork {
public:
    explicit BodyMoverIkWork(Allocator& allocator) noexcept : from(allocator), to(allocator) {
    }

    Array<Vec3d> from;
    Array<Vec3d> to;
};

Vec3 ClampBodyAlpha(const Vec3& alpha) noexcept {
    return ComponentMin(ComponentMax(alpha, Vec3::Zero()), Vec3::One());
}

// 축마다 정도를 곱한 회전이다. 각은 X, Y, Z 축의 순서로 잰다(UE Euler).
Quatd ScaleBodyRotation(const Quatd& rotation, const Vec3& axisAlpha) noexcept {
    auto angles = Rotator<double>::TryFromQuaternion(rotation);
    if (!angles) {
        return Quatd::Identity();
    }

    return Rotator<double>(angles.Value().pitch * axisAlpha.y, angles.Value().yaw * axisAlpha.z,
                           angles.Value().roll * axisAlpha.x)
        .ToQuaternion();
}

} // namespace

Result<bool> BodyMoverIkSolver::Bind(const IkBindContext& context, IkBindReport& report) noexcept {
    goals_.Clear();
    if (!math::IsFinite(settings_.positionAlpha) || !math::IsFinite(settings_.rotationAlpha) ||
        !settings_.positionPositive.IsFinite() || !settings_.positionNegative.IsFinite() ||
        !settings_.rotationAxisAlpha.IsFinite()) {
        report = {IkBindIssue::InvalidSetting, {}};
        return Result<bool>::Success(false);
    }

    settings_.positionAlpha = math::Clamp(settings_.positionAlpha, 0.0f, 1.0f);
    settings_.rotationAlpha = math::Clamp(settings_.rotationAlpha, 0.0f, 1.0f);
    settings_.positionPositive = ClampBodyAlpha(settings_.positionPositive);
    settings_.positionNegative = ClampBodyAlpha(settings_.positionNegative);
    settings_.rotationAxisAlpha = ClampBodyAlpha(settings_.rotationAxisAlpha);
    const int32 body = ik_detail::FindMovableBone(context, settings_.bodyBone, report);
    if (body < 0) {
        return Result<bool>::Success(false);
    }

    body_ = static_cast<uint32>(body);
    for (const BodyMoverIkGoal& setting : settings_.goals) {
        if (!math::IsFinite(setting.influence)) {
            report = {IkBindIssue::InvalidSetting, setting.goal};
            return Result<bool>::Success(false);
        }

        const int32 goal = ik_detail::FindGoal(context, setting.goal, report);
        if (goal < 0) {
            continue;
        }

        BoundGoal bound;
        bound.goal = static_cast<usize>(goal);
        bound.bone = context.goals[bound.goal].bone;
        bound.influence =
            static_cast<double>(math::Clamp(setting.influence, 0.0f, MaximumBodyInfluence));
        if (auto added = goals_.TryPushBack(bound); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (goals_.IsEmpty() && report.issue == IkBindIssue::None) {
        report = {IkBindIssue::MissingGoal, {}};
    }

    return Result<bool>::Success(!goals_.IsEmpty());
}

Result<UniquePtr<IkSolverWork>> BodyMoverIkSolver::CreateWork(Allocator& allocator) const noexcept {
    auto work = UniquePtr<BodyMoverIkWork>::TryMake(allocator, allocator);
    if (!work) {
        return Result<UniquePtr<IkSolverWork>>::Failure(work.Error());
    }

    if (auto reserved = work.Value()->from.TryReserve(goals_.Size()); !reserved) {
        return Result<UniquePtr<IkSolverWork>>::Failure(reserved.Error());
    }

    if (auto reserved = work.Value()->to.TryReserve(goals_.Size()); !reserved) {
        return Result<UniquePtr<IkSolverWork>>::Failure(reserved.Error());
    }

    return Result<UniquePtr<IkSolverWork>>::Success(Move(work.Value()));
}

IkSolveOutcome BodyMoverIkSolver::Solve(const IkSolveInput& input, IkPose& pose,
                                        IkSolverWork& work) const noexcept {
    BodyMoverIkWork& points = static_cast<BodyMoverIkWork&>(work);
    points.from.Clear();
    points.to.Clear();
    for (const BoundGoal& bound : goals_) {
        const IkResolvedGoal& goal = input.goals[bound.goal];
        if (!goal.isEnabled) {
            continue;
        }

        if (!goal.IsFinite()) {
            return IkSolveOutcome::Rejected;
        }

        // CreateWork가 목표의 수만큼 자리를 잡아 두어 실패하지 않는다.
        const Vec3d from = pose.Component(bound.bone).translation;
        const bool added = points.from.TryPushBack(from).IsOk() &&
                           points.to.TryPushBack(Lerp(from, goal.position, bound.influence)).IsOk();
        ROCKS_ASSERT(added);
    }

    if (points.from.IsEmpty()) {
        return IkSolveOutcome::Unchanged;
    }

    const Vec3d fromCenter = ik_detail::CenterOf(points.from.View());
    const Vec3d toCenter = ik_detail::CenterOf(points.to.View());
    const Vec3d offset = toCenter - fromCenter;
    const Vec3d weight(offset.x > 0.0 ? settings_.positionPositive.x : settings_.positionNegative.x,
                       offset.y > 0.0 ? settings_.positionPositive.y : settings_.positionNegative.y,
                       offset.z > 0.0 ? settings_.positionPositive.z
                                      : settings_.positionNegative.z);
    const Vec3d move = offset * weight * static_cast<double>(settings_.positionAlpha);
    const Quatd fitted =
        ik_detail::FitRotation(points.from.View(), points.to.View(), fromCenter, toCenter);
    const Quatd turn = ik_detail::BlendRotation(
        Quatd::Identity(), ScaleBodyRotation(fitted, settings_.rotationAxisAlpha),
        static_cast<double>(settings_.rotationAlpha));
    if (move == Vec3d::Zero() && turn == Quatd::Identity()) {
        return IkSolveOutcome::Unchanged;
    }

    Transform3d component = pose.Component(body_);
    component.translation += move;
    component.rotation = turn * component.rotation;
    return pose.MoveBone(body_, component) ? IkSolveOutcome::Changed : IkSolveOutcome::Rejected;
}

} // namespace rocks
