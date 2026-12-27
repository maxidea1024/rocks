#include <Core/Assert.h>
#include <Core/Move.h>
#include <IkRig/IkGoalResolver.h>
#include <IkRig/IkRigRunner.h>

namespace rocks {

IkRigRunner::IkRigRunner(Allocator& allocator) noexcept
    : allocator_(&allocator), pose_(allocator), values_(allocator), resolved_(allocator),
      works_(allocator) {
}

// 솔버와 작업 메모리가 연결을 가리킬 수 있으므로, 앞의 연결은 마지막에 놓는다.
IkRigRunner& IkRigRunner::operator=(IkRigRunner&& other) noexcept {
    if (this != &other) {
        works_ = Move(other.works_);
        resolved_ = Move(other.resolved_);
        values_ = Move(other.values_);
        pose_ = Move(other.pose_);
        binding_ = Move(other.binding_);
        allocator_ = other.allocator_;
    }

    return *this;
}

// 비율이 0이면 목표가 본의 자리와 비트까지 같다.
IkGoal IkRigRunner::DefaultGoal(Name name) noexcept {
    IkGoal made;
    made.name = name;
    made.positionAlpha = 0.0f;
    made.rotationAlpha = 0.0f;
    return made;
}

Result<void> IkRigRunner::Bind(SharedPtr<const IkRigBinding> binding) noexcept {
    ROCKS_ASSERT(binding.Get() != nullptr);
    if (binding.Get() == binding_.Get()) {
        return Result<void>::Success();
    }

    // 실패하면 앞의 연결이 남도록 따로 만들어 옮긴다.
    IkPose pose(*allocator_);
    if (auto prepared = pose.Prepare(binding->Hierarchy()); !prepared) {
        return prepared;
    }

    Array<IkResolvedGoal> resolved(*allocator_);
    if (auto sized = resolved.TryResize(binding->GoalBones().Size()); !sized) {
        return sized;
    }

    Array<GoalValue> values(*allocator_);
    for (const IkRigGoal& goal : binding->Template().Goals()) {
        GoalValue value;
        value.goal = DefaultGoal(goal.name);
        for (const GoalValue& old : values_) {
            if (old.goal.name == goal.name) {
                value.goal = old.goal;
                value.foundName = old.goal.sourceBone;
                value.foundBone = binding->Hierarchy().FindBone(old.goal.sourceBone);
            }
        }

        if (auto added = values.TryPushBack(value); !added) {
            return added;
        }
    }

    Array<UniquePtr<IkSolverWork>> works(*allocator_);
    for (const IkRigBinding::Solver& entry : binding->Solvers()) {
        auto work = entry.solver->CreateWork(*allocator_);
        if (!work) {
            return Result<void>::Failure(work.Error());
        }

        ROCKS_ASSERT(work.Value().Get() != nullptr);
        if (auto added = works.TryPushBack(Move(work.Value())); !added) {
            return added;
        }
    }

    pose_ = Move(pose);
    values_ = Move(values);
    resolved_ = Move(resolved);
    works_ = Move(works);
    // 앞의 뼈대는 앞의 pose와 작업 메모리를 버린 다음에 놓는다.
    binding_ = Move(binding);
    return Result<void>::Success();
}

Result<void> IkRigRunner::SetGoal(const IkGoal& goal) noexcept {
    ROCKS_ASSERT(binding_.Get() != nullptr);
    if (!IsValidIkGoal(goal)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const int32 index = binding_->Template().FindGoal(goal.name);
    if (index < 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    GoalValue& value = values_[static_cast<usize>(index)];
    // 본을 찾는 일은 본 수에 비례하므로 이름이 바뀔 때만 한다.
    if (goal.sourceBone != Name{} && value.foundName != goal.sourceBone) {
        value.foundName = goal.sourceBone;
        value.foundBone = binding_->Hierarchy().FindBone(goal.sourceBone);
    }

    value.goal = goal;
    return Result<void>::Success();
}

bool IkRigRunner::IsSourceBoneMissing(Name goal) const noexcept {
    ROCKS_ASSERT(binding_.Get() != nullptr);
    const int32 index = binding_->Template().FindGoal(goal);
    if (index < 0) {
        return false;
    }

    const GoalValue& value = values_[static_cast<usize>(index)];
    return value.goal.sourceBone != Name{} && value.foundBone < 0;
}

Result<void> IkRigRunner::ClearGoal(Name goal) noexcept {
    ROCKS_ASSERT(binding_.Get() != nullptr);
    const int32 index = binding_->Template().FindGoal(goal);
    if (index < 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    values_[static_cast<usize>(index)].goal = DefaultGoal(goal);
    return Result<void>::Success();
}

void IkRigRunner::ClearGoals() noexcept {
    for (GoalValue& value : values_) {
        value.goal = DefaultGoal(value.goal.name);
    }
}

void IkRigRunner::Forget() noexcept {
    for (const UniquePtr<IkSolverWork>& work : works_) {
        work->Forget();
    }
}

IkRigSolveResult IkRigRunner::Solve(const IkRigSolveInput& input,
                                    Span<Transform3f> local) noexcept {
    ROCKS_ASSERT(binding_.Get() != nullptr);
    pose_.Load(local);
    return SolveLoaded(input, local);
}

IkRigSolveResult IkRigRunner::Solve(const IkRigSolveInput& input, Span<Transform3f> local,
                                    Span<const uint16> evaluated) noexcept {
    ROCKS_ASSERT(binding_.Get() != nullptr);
    pose_.Load(local, evaluated);
    return SolveLoaded(input, local);
}

IkRigSolveResult IkRigRunner::SolveLoaded(const IkRigSolveInput& input,
                                          Span<Transform3f> local) noexcept {
    const Span<const IkGoalBone> bones = binding_->GoalBones();
    const Span<const uint32> indices = binding_->GoalIndices();
    for (usize index = 0; index < bones.Size(); ++index) {
        const GoalValue& value = values_[indices[index]];
        resolved_[index] = ResolveIkGoal(value.goal, bones[index].bone, value.SourceBone(),
                                         input.componentToWorld, pose_);
    }

    const IkSolveInput solve{resolved_.View(), input.updatesMemory};
    const Span<const IkRigBinding::Solver> solvers = binding_->Solvers();
    IkRigSolveResult result;
    for (usize index = 0; index < solvers.Size(); ++index) {
        switch (solvers[index].solver->Solve(solve, pose_, *works_[index])) {
        case IkSolveOutcome::Unchanged:
            break;
        case IkSolveOutcome::Changed:
            result.isChanged = true;
            break;
        case IkSolveOutcome::Rejected:
            if (result.rejectedSolver == IkRigSolveResult::NoSolver) {
                result.rejectedSolver = solvers[index].index;
            }

            break;
        }
    }

    if (result.isChanged) {
        pose_.Store(local);
    }

    return result;
}

} // namespace rocks
