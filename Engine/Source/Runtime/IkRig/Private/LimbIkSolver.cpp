#include "LimbIkSolver.h"

#include "IkBinding.h"
#include "IkChainWork.h"
#include "IkMath.h"
#include "IkSettings.h"
#include "IkSettingValues.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <IkRig/LimbIk.h>

namespace rocks {

namespace {

constexpr usize MinimumLimbBones = 3;
// 목표와 발의 방향이 이만큼 같으면 다리를 돌리지 않는다. 이미 닿은 다리의 값을 건드리지 않는다.
constexpr double AimTolerance = 1.0e-4;

class LimbIkWork final : public IkChainWork {
public:
    explicit LimbIkWork(Allocator& allocator) noexcept
        : IkChainWork(allocator), joints(allocator), scratch(allocator) {
    }

    void Forget() noexcept override {
        memory = {};
    }

    // 푼 뒤의 관절이다. positions는 풀기 전이다.
    Array<Vec3d> joints;
    LimbIkScratch scratch;
    LimbBendMemory memory;
};

// 사슬 전체를 돌려 끝이 goal 쪽을 보게 한다. 돌렸으면 참이다.
bool AimLimb(IkChainWork& work, const Vec3d& goal) noexcept {
    const Vec3d hip = work.positions[0];
    const Vec3d from = ik_detail::SafeNormal(work.positions.View().Last() - hip);
    const Vec3d to = ik_detail::SafeNormal(goal - hip);
    if (from == Vec3d::Zero() || to == Vec3d::Zero() || from.Equals(to, AimTolerance)) {
        return false;
    }

    work.Rotate(ik_detail::RotationBetween(from, to));
    return true;
}

} // namespace

Result<bool> LimbIkSolver::Bind(const IkBindContext& context, IkBindReport& report) noexcept {
    report = {};
    LimbIkOptions& options = settings_.options;
    if (!ik_detail::IsFiniteSetting(settings_)) {
        report = {IkBindIssue::InvalidSetting, {}};
        return Result<bool>::Success(false);
    }

    options.reachPrecision = math::Max(options.reachPrecision, 0.0f);
    options.pullDistribution = math::Clamp(options.pullDistribution, 0.0f, 1.0f);
    options.reachStepAlpha = math::Clamp(options.reachStepAlpha, 0.0f, 1.0f);
    const int32 goal = ik_detail::FindGoal(context, settings_.goal, report);
    if (goal < 0) {
        return Result<bool>::Success(false);
    }

    goal_ = static_cast<usize>(goal);
    return ik_detail::GatherChain(context, settings_.startBone, settings_.endBone, MinimumLimbBones,
                                  chain_, report);
}

Result<UniquePtr<IkSolverWork>> LimbIkSolver::CreateWork(Allocator& allocator) const noexcept {
    auto work = UniquePtr<LimbIkWork>::TryMake(allocator, allocator);
    if (!work) {
        return Result<UniquePtr<IkSolverWork>>::Failure(work.Error());
    }

    LimbIkWork& limb = *work.Value();
    auto reserved = limb.Reserve(chain_.Size());
    if (reserved) {
        reserved = limb.joints.TryResize(chain_.Size());
    }

    if (reserved) {
        reserved = limb.scratch.Reserve(chain_.Size());
    }

    if (!reserved) {
        return Result<UniquePtr<IkSolverWork>>::Failure(reserved.Error());
    }

    return Result<UniquePtr<IkSolverWork>>::Success(Move(work.Value()));
}

Result<UniquePtr<IkSolver>> LimbIkSolver::CloneUnbound(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings_, allocator);
}

IkSolveOutcome LimbIkSolver::Solve(const IkSolveInput& input, IkPose& pose,
                                   IkSolverWork& work) const noexcept {
    const IkResolvedGoal& goal = input.goals[goal_];
    if (!goal.isEnabled || !pose.IsEvaluated(chain_.View().Last())) {
        return IkSolveOutcome::Unchanged;
    }

    if (!goal.IsUsable()) {
        return IkSolveOutcome::Rejected;
    }

    LimbIkWork& limb = static_cast<LimbIkWork&>(work);
    limb.Read(pose, chain_.View());
    bool changed = AimLimb(limb, goal.position);
    for (usize link = 0; link < chain_.Size(); ++link) {
        limb.joints[link] = limb.positions[link];
    }

    LimbBendMemory memory = limb.memory;
    changed = SolveLimb(limb.joints.View(), goal.position, limb.rotations[0], settings_.options,
                        limb.scratch, &memory) ||
              changed;

    // 비틀기의 각은 돌리기 전의 발에서 잰다.
    const usize last = chain_.Size() - 1;
    double twist = 0.0;
    const Vec3d limbAxis = ik_detail::SafeNormal(limb.joints[last] - limb.joints[0]);
    if (settings_.correctsTwist && limbAxis != Vec3d::Zero()) {
        twist = ik_detail::AngleAround(
            limbAxis, ik_detail::AxisOf(limb.rotations[last], settings_.endForwardAxis),
            ik_detail::AxisOf(goal.rotation, settings_.endForwardAxis));
    }

    // 본마다 새 자리에 맞게 가장 짧게 돌린다.
    for (usize link = 0; link < last; ++link) {
        limb.rotations[link] =
            ik_detail::RotationBetween(limb.positions[link + 1] - limb.positions[link],
                                       limb.joints[link + 1] - limb.joints[link]) *
            limb.rotations[link];
    }

    for (usize link = 0; link < chain_.Size(); ++link) {
        limb.positions[link] = limb.joints[link];
    }

    if (twist != 0.0) {
        limb.Rotate(Quatd::FromUnitAxisAngle(limbAxis, twist));
        changed = true;
    }

    if (!changed && limb.rotations[last] == goal.rotation) {
        return IkSolveOutcome::Unchanged;
    }

    limb.rotations[last] = goal.rotation;
    if (!pose.MoveBones(chain_.View(), limb.positions.View(), limb.rotations.View())) {
        return IkSolveOutcome::Rejected;
    }

    if (input.updatesMemory) {
        limb.memory = memory;
    }

    return IkSolveOutcome::Changed;
}

} // namespace rocks
