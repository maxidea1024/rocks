#include <Core/Assert.h>
#include <Core/Move.h>
#include <IkRig/IkBindContext.h>
#include <IkRig/IkBindReport.h>
#include <IkRig/IkRigBinding.h>

namespace rocks {

IkRigBinding::IkRigBinding(SharedPtr<const IkRigTemplate> rig, Allocator& allocator) noexcept
    : rig_(Move(rig)), hierarchy_(allocator), goalBones_(allocator), goalIndices_(allocator),
      solvers_(allocator), issues_(allocator) {
}

Result<void> IkRigBinding::Build(const IkHierarchyInput& hierarchy, Allocator& allocator) noexcept {
    if (auto built = hierarchy_.Build(hierarchy); !built) {
        return built;
    }

    if (auto bound = BindGoals(); !bound) {
        return bound;
    }

    return BindSolvers(allocator);
}

Result<void> IkRigBinding::BindGoals() noexcept {
    const Span<const IkRigGoal> goals = rig_->Goals();
    for (usize index = 0; index < goals.Size(); ++index) {
        const int32 bone = hierarchy_.FindBone(goals[index].bone);
        if (bone < 0) {
            IkRigBindIssue issue;
            issue.issue = IkBindIssue::MissingBone;
            issue.name = goals[index].bone;
            if (auto added = issues_.TryPushBack(issue); !added) {
                return added;
            }

            continue;
        }

        if (auto added =
                goalBones_.TryPushBack(IkGoalBone{goals[index].name, static_cast<uint32>(bone)});
            !added) {
            return added;
        }

        if (auto added = goalIndices_.TryPushBack(static_cast<uint32>(index)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> IkRigBinding::BindSolvers(Allocator& allocator) noexcept {
    Array<bool> excluded(allocator);
    if (auto sized = excluded.TryResize(hierarchy_.BoneCount()); !sized) {
        return sized;
    }

    for (const Name name : rig_->ExcludedBones()) {
        if (const int32 bone = hierarchy_.FindBone(name); bone >= 0) {
            excluded[static_cast<usize>(bone)] = true;
        }
    }

    const IkBindContext context{hierarchy_, goalBones_.View(), excluded.View()};
    for (const IkRigTemplate::Solver& source : rig_->Solvers()) {
        auto cloned = source.solver->CloneUnbound(allocator);
        if (!cloned) {
            return Result<void>::Failure(cloned.Error());
        }

        ROCKS_ASSERT(cloned.Value().Get() != nullptr);
        IkBindReport report;
        auto bound = cloned.Value()->Bind(context, report);
        if (!bound) {
            return Result<void>::Failure(bound.Error());
        }

        // 솔버는 메시에 있는 목표만 본다.
        if (report.issue == IkBindIssue::MissingGoal && rig_->FindGoal(report.name) >= 0) {
            report.issue = IkBindIssue::GoalWithoutBone;
        }

        if (!bound.Value() || report.issue != IkBindIssue::None) {
            if (auto added = issues_.TryPushBack(
                    IkRigBindIssue{report.issue, report.name, source.index, !bound.Value()});
                !added) {
                return added;
            }
        }

        if (!bound.Value()) {
            continue;
        }

        if (auto added = solvers_.TryPushBack(Solver{source.index, Move(cloned.Value())}); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<const IkRigBinding>> BindIkRig(SharedPtr<const IkRigTemplate> rig,
                                                const IkHierarchyInput& hierarchy,
                                                Allocator& allocator) noexcept {
    using Made = Result<SharedPtr<const IkRigBinding>>;
    ROCKS_ASSERT(rig.Get() != nullptr);
    auto made = SharedPtr<IkRigBinding>::TryMake(allocator, Move(rig), allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    if (auto built = made.Value()->Build(hierarchy, allocator); !built) {
        return Made::Failure(built.Error());
    }

    return Made::Success(Move(made.Value()));
}

} // namespace rocks
