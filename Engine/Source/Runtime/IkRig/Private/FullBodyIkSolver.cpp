#include "FullBodyIkSolver.h"

#include "FullBodyIkModel.h"
#include "FullBodyIkPose.h"
#include "FullBodyIkWork.h"
#include "IkBinding.h"
#include "IkSettings.h"
#include "IkSettingValues.h"

#include <Core/Assert.h>

namespace rocks {

namespace {

// 전신 솔버가 움직일 수 있는 본인지 본다. 아니면 부모를 따라간다.
bool CanHaveBody(const IkBindContext& context, uint32 bone) noexcept {
    return !context.hierarchy.IsVirtual(bone) &&
           (context.excluded.IsEmpty() || !context.excluded[bone]);
}

// 풀지 않는 본을 건너뛴 부모다. bone은 root의 자손이어야 한다.
uint32 SolvedParent(const IkBindContext& context, uint32 root, uint32 bone) noexcept {
    do {
        bone = static_cast<uint32>(context.hierarchy.ParentIndex(bone));
    } while (bone != root && !CanHaveBody(context, bone));

    return bone;
}

} // namespace

Result<bool> FullBodyIkSolver::Bind(const IkBindContext& context, IkBindReport& report) noexcept {
    report = {};
    targets_.Clear();
    goals_.Clear();
    if (!ik_detail::IsFiniteSetting(settings_)) {
        report = {IkBindIssue::InvalidSetting, {}};
        return Result<bool>::Success(false);
    }

    tuning_ = ClampTuning(TuningOf(settings_));

    const int32 root = ik_detail::FindMovableBone(context, settings_.rootBone, report);
    if (root < 0) {
        return Result<bool>::Success(false);
    }

    if (!CanHaveBody(context, static_cast<uint32>(root))) {
        report = {IkBindIssue::ExcludedBone, settings_.rootBone};
        return Result<bool>::Success(false);
    }

    auto bound = BindTargets(context, static_cast<uint32>(root), report);
    if (!bound || !bound.Value()) {
        return bound;
    }

    if (auto joined = BindNodes(context, static_cast<uint32>(root)); !joined) {
        return Result<bool>::Failure(joined.Error());
    }

    BindBoneSettings(context, report);
    return bound;
}

Result<bool> FullBodyIkSolver::BindTargets(const IkBindContext& context, uint32 root,
                                           IkBindReport& report) noexcept {
    for (const FullBodyIkGoal& setting : settings_.goals) {
        if (!ik_detail::IsFiniteSetting(setting)) {
            report = {IkBindIssue::InvalidSetting, setting.goal};
            continue;
        }

        const int32 goal = ik_detail::FindGoal(context, setting.goal, report);
        if (goal < 0) {
            continue;
        }

        const usize goalIndex = static_cast<usize>(goal);
        if (!context.hierarchy.IsAncestorOrSelf(root, context.goals[goalIndex].bone)) {
            report = {IkBindIssue::NotAnAncestor, setting.goal};
            continue;
        }

        FullBodyIkTarget target;
        ReadTargetSettings(setting, target);
        if (auto added = goals_.TryPushBack(goalIndex); !added) {
            return Result<bool>::Failure(added.Error());
        }

        if (auto added = targets_.TryPushBack(target); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (targets_.IsEmpty() && report.issue == IkBindIssue::None) {
        report = {IkBindIssue::MissingGoal, {}};
    }

    return Result<bool>::Success(!targets_.IsEmpty());
}

Result<void> FullBodyIkSolver::BindNodes(const IkBindContext& context, uint32 root) noexcept {
    // 본마다의 노드 번호다. 아직 번호가 없는 풀 본은 Wanted다.
    constexpr int32 None = -1;
    constexpr int32 Wanted = -2;
    const IkHierarchy& hierarchy = context.hierarchy;
    Allocator& allocator = joints_.GetAllocator();
    Array<int32> nodeOf(allocator);
    if (auto sized = nodeOf.TryResize(hierarchy.BoneCount()); !sized) {
        return sized;
    }

    for (int32& node : nodeOf) {
        node = None;
    }

    nodeOf[root] = Wanted;
    for (const usize goal : goals_) {
        for (uint32 bone = context.goals[goal].bone; bone != root;
             bone = SolvedParent(context, root, bone)) {
            nodeOf[bone] = Wanted;
        }
    }

    bones_.Clear();
    Array<int32> parents(allocator);
    const auto visit = [&](uint32 bone) noexcept -> Result<void> {
        if (nodeOf[bone] != Wanted) {
            return Result<void>::Success();
        }

        nodeOf[bone] = static_cast<int32>(bones_.Size());
        if (auto added = bones_.TryPushBack(bone); !added) {
            return added;
        }

        return parents.TryPushBack(bone == root ? None : nodeOf[SolvedParent(context, root, bone)]);
    };
    if (auto visited = visit(root); !visited) {
        return visited;
    }

    for (const uint32 bone : hierarchy.Descendants(root)) {
        if (auto visited = visit(bone); !visited) {
            return visited;
        }
    }

    for (usize index = 0; index < targets_.Size(); ++index) {
        targets_[index].node = static_cast<uint32>(nodeOf[context.goals[goals_[index]].bone]);
    }

    if (auto sized = joints_.TryResize(bones_.Size()); !sized) {
        return sized;
    }

    if (auto sized = order_.TryResize(bones_.Size()); !sized) {
        return sized;
    }

    if (auto sized = bodyOf_.TryResize(bones_.Size()); !sized) {
        return sized;
    }

    const usize bodyCount = BuildFullBodyModel(parents.View(), targets_.View(), joints_.View(),
                                               order_.View(), bodyOf_.View());
    if (auto shrunk = joints_.TryResize(bodyCount); !shrunk) {
        return shrunk;
    }

    return order_.TryResize(bodyCount - 1);
}

void FullBodyIkSolver::BindBoneSettings(const IkBindContext& context,
                                        IkBindReport& report) noexcept {
    for (const FullBodyIkBone& setting : settings_.bones) {
        const int32 bone = context.hierarchy.FindBone(setting.bone);
        if (bone < 0 || !ik_detail::IsFiniteSetting(setting)) {
            report = {bone < 0 ? IkBindIssue::MissingBone : IkBindIssue::InvalidSetting,
                      setting.bone};
            continue;
        }

        bool isFound = false;
        for (FullBodyIkJoint& joint : joints_) {
            if (bones_[joint.node] == static_cast<uint32>(bone)) {
                ReadJointSettings(setting, joint);
                isFound = true;
            }
        }

        if (!isFound) {
            report = {IkBindIssue::BoneNotInChain, setting.bone};
        }
    }
}

Result<UniquePtr<IkSolverWork>> FullBodyIkSolver::CreateWork(Allocator& allocator) const noexcept {
    auto work = UniquePtr<FullBodyIkWork>::TryMake(allocator, allocator);
    if (!work) {
        return Result<UniquePtr<IkSolverWork>>::Failure(work.Error());
    }

    if (auto reserved = work.Value()->Reserve(joints_.Size(), targets_.Size(), bones_.Size());
        !reserved) {
        return Result<UniquePtr<IkSolverWork>>::Failure(reserved.Error());
    }

    return Result<UniquePtr<IkSolverWork>>::Success(Move(work.Value()));
}

Result<UniquePtr<IkSolver>> FullBodyIkSolver::CloneUnbound(Allocator& allocator) const noexcept {
    return ik_detail::MakeIkSolver(settings_, allocator);
}

IkSolveOutcome FullBodyIkSolver::Solve(const IkSolveInput& input, IkPose& pose,
                                       IkSolverWork& work) const noexcept {
    FullBodyIkWork& body = static_cast<FullBodyIkWork&>(work);
    // 이 솔버가 지금 연결된 메시로 만든 작업 메모리여야 한다.
    ROCKS_ASSERT(body.bodies.Size() == joints_.Size() && body.pins.Size() == targets_.Size() &&
                 body.bones.Size() == bones_.Size());
    if (!ReadGoals(input, body)) {
        return IkSolveOutcome::Rejected;
    }

    for (usize node = 0; node < bones_.Size(); ++node) {
        // 계산하지 않은 본은 꺼진 목표의 사슬에만 있다. 풀 때 읽지 않는다.
        if (pose.IsEvaluated(bones_[node])) {
            const Transform3d& bone = pose.Component(bones_[node]);
            body.positions[node] = bone.translation;
            body.rotations[node] = bone.rotation;
        }
    }

    const FullBodyIkModel model{joints_.View(), order_.View(), targets_.View(), bodyOf_.View()};
    const FullBodyIkState state{
        body.bodies.View(),    body.pins.View(),      body.points.View(), body.movedPoints.View(),
        body.positions.View(), body.rotations.View(), body.isMoved.View()};
    if (!SolveFullBodyPose(tuning_, model, state)) {
        return IkSolveOutcome::Unchanged;
    }

    // 꺼진 목표의 본은 놓지 않는다. 부모를 따라간다.
    usize count = 0;
    for (usize node = 0; node < bones_.Size(); ++node) {
        if (body.isMoved[node]) {
            body.bones[count] = bones_[node];
            body.positions[count] = body.positions[node];
            body.rotations[count] = body.rotations[node];
            ++count;
        }
    }

    return pose.MoveBones(body.bones.View().Left(count), body.positions.View().Left(count),
                          body.rotations.View().Left(count))
               ? IkSolveOutcome::Changed
               : IkSolveOutcome::Rejected;
}

bool FullBodyIkSolver::ReadGoals(const IkSolveInput& input, FullBodyIkWork& work) const noexcept {
    for (usize index = 0; index < targets_.Size(); ++index) {
        const IkResolvedGoal& goal = input.goals[goals_[index]];
        FullBodyIkPin& pin = work.pins[index];
        pin = {};
        if (!goal.isEnabled) {
            continue;
        }

        if (!goal.IsUsable()) {
            return false;
        }

        pin.isActive = true;
        pin.target = goal.position;
        pin.targetRotation = goal.rotation;
    }

    return true;
}

} // namespace rocks
