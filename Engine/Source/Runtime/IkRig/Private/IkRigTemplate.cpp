#include "IkRigLog.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <IkRig/IkRig.generated.h>
#include <IkRig/IkRig.h>
#include <IkRig/IkRigTemplate.h>
#include <IkRig/IkRigValidateContext.h>
#include <IkRig/IkSolverDefinition.generated.h>
#include <IkRig/IkSolverDefinition.h>
#include <Object/ObjectRegistry.h>

// rig의 검사와 실행 사본 만들기다(Docs/Design/IkRig 5.1절).
namespace rocks {

namespace {

using IssueKind = IkRigIssue::Kind;

// 에셋 id의 글자가 넉넉히 들어가는 크기다.
constexpr usize RigIdTextBytes = 64;
// 잘못이 있는 칸의 글자가 넉넉히 들어가는 크기다. 예: solvers[2].settings.goals[13].
constexpr usize IssuePlaceBytes = 96;

// handle의 T를 빌려 fn(값)을 부른다. 오류: 빌리지 못함, fn의 오류.
template <class T, class Fn>
Result<void> ReadIkObject(ObjectRegistry& assets, const ObjectAccessContext& access,
                          ObjectHandle handle, Fn&& fn) noexcept {
    auto borrowed = assets.Resolve<T>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    const T& value = *data.Value();
    return fn(value);
}

// goals[index]의 이름이 앞에서 나왔는지다.
bool IsRepeatedGoal(Span<const IkRigGoal> goals, usize index) noexcept {
    for (usize before = 0; before < index; ++before) {
        if (goals[before].name == goals[index].name) {
            return true;
        }
    }

    return false;
}

Result<void> CheckGoals(Span<const IkRigGoal> goals, Array<IkRigIssue>& out) noexcept {
    for (usize index = 0; index < goals.Size(); ++index) {
        const IkRigGoal& goal = goals[index];
        const bool isUnnamed = goal.name == Name{};
        const struct {
            bool isWrong;
            IssueKind kind;
        } checks[] = {
            {isUnnamed, IssueKind::EmptyGoalName},
            {!isUnnamed && IsRepeatedGoal(goals, index), IssueKind::RepeatedGoalName},
            {goal.bone == Name{}, IssueKind::EmptyGoalBone},
        };
        for (const auto& check : checks) {
            if (!check.isWrong) {
                continue;
            }

            if (auto added = out.TryPushBack(
                    IkRigIssue{.kind = check.kind, .goal = static_cast<uint32>(index)});
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> CheckSolver(ObjectRegistry& assets, const ObjectAccessContext& access,
                         Span<const IkRigGoal> goals, ObjectHandle handle, uint32 index,
                         Array<IkRigIssue>& out) noexcept {
    if (handle == ObjectHandle{}) {
        return out.TryPushBack(IkRigIssue{.kind = IssueKind::EmptySolver, .solver = index});
    }

    IkRigValidateContext context(goals, index, out);
    auto read = ReadIkObject<IkSolverDefinition>(
        assets, access, handle, [&](const IkSolverDefinition& definition) noexcept {
            if (definition.isEnabled) {
                definition.Validate(context);
            }

            return Result<void>::Success();
        });
    if (!read && read.Error() == ErrorCode::OutOfMemory) {
        return read;
    }

    if (!read) {
        return out.TryPushBack(IkRigIssue{.kind = IssueKind::UnreadableSolver, .solver = index});
    }

    return context.Finish();
}

Result<void> CheckRig(ObjectRegistry& assets, const ObjectAccessContext& access, const IkRig& rig,
                      Array<IkRigIssue>& out) noexcept {
    if (auto checked = CheckGoals(rig.goals.View(), out); !checked) {
        return checked;
    }

    const Span<const ObjectHandle> solvers = rig.solvers.View();
    for (usize index = 0; index < solvers.Size(); ++index) {
        if (auto checked = CheckSolver(assets, access, rig.goals.View(), solvers[index],
                                       static_cast<uint32>(index), out);
            !checked) {
            return checked;
        }
    }

    for (usize index = 0; index < rig.excludedBones.Size(); ++index) {
        if (rig.excludedBones[index] != Name{}) {
            continue;
        }

        if (auto added = out.TryPushBack(IkRigIssue{.kind = IssueKind::EmptyExcludedBone,
                                                    .item = static_cast<uint32>(index)});
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 잘못이 있는 칸이다. 예: goals[3], solvers[1].settings.bones[2], excludedBones[0].
void AppendIssuePlace(const IkRigIssue& issue, StringBuilderBase& out) noexcept {
    if (issue.goal != IkRigIssue::None) {
        out.AppendFormat("goals[{}]", issue.goal);
        return;
    }

    if (issue.solver == IkRigIssue::None) {
        out.AppendFormat("excludedBones[{}]", issue.item);
        return;
    }

    out.AppendFormat("solvers[{}]", issue.solver);
    const StringView field(issue.field);
    if (!field.IsEmpty()) {
        out.AppendFormat(".{}", field);
    }

    if (issue.item != IkRigIssue::None) {
        out.AppendFormat("[{}]", issue.item);
    }
}

} // namespace

const char* DescribeIkRigIssue(IkRigIssue::Kind kind) noexcept {
    switch (kind) {
    case IssueKind::EmptyGoalName:
        return "the goal has no name";
    case IssueKind::RepeatedGoalName:
        return "an earlier goal has the same name";
    case IssueKind::EmptyGoalBone:
        return "the goal has no bone";
    case IssueKind::EmptySolver:
        return "the solver entry is empty";
    case IssueKind::UnreadableSolver:
        return "the solver can't be read";
    case IssueKind::EmptyExcludedBone:
        return "the excluded bone has no name";
    case IssueKind::MissingBone:
        return "no bone is set";
    case IssueKind::MissingGoal:
        return "no goal is set";
    case IssueKind::UnknownGoal:
        return "the goal is not in the goal list";
    case IssueKind::EmptyList:
        return "the list needs at least one entry";
    case IssueKind::InvalidSetting:
        return "a value is not finite";
    }

    return "unknown issue";
}

int32 IkRigTemplate::FindGoal(Name name) const noexcept {
    for (usize index = 0; index < goals_.Size(); ++index) {
        // 빈 이름의 목표는 만들 때 뺐다.
        if (goals_[index].name == name) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

// 실행 사본 하나를 만드는 동안의 상태다.
class IkRigTemplateBuilder {
public:
    IkRigTemplateBuilder(ObjectRegistry& assets, const ObjectAccessContext& access,
                         Allocator& allocator) noexcept
        : assets_(assets), access_(access), allocator_(allocator) {
    }

    Result<SharedPtr<const IkRigTemplate>> Build(ObjectHandle handle) noexcept {
        using Made = Result<SharedPtr<const IkRigTemplate>>;
        auto made = SharedPtr<IkRigTemplate>::TryMake(allocator_, allocator_);
        if (!made) {
            return Made::Failure(made.Error());
        }

        output_ = made.Value().Get();
        auto filled = ReadIkObject<IkRig>(
            assets_, access_, handle, [&](const IkRig& rig) noexcept { return Fill(handle, rig); });
        return filled ? Made::Success(Move(made.Value())) : Made::Failure(filled.Error());
    }

private:
    Result<void> Fill(ObjectHandle handle, const IkRig& rig) noexcept {
        if (auto named = NameOutput(handle, rig); !named) {
            return named;
        }

        if (auto warned = WarnIssues(rig); !warned) {
            return warned;
        }

        if (auto added = AddGoals(rig.goals.View()); !added) {
            return added;
        }

        const Span<const ObjectHandle> solvers = rig.solvers.View();
        for (usize index = 0; index < solvers.Size(); ++index) {
            if (auto added = AddSolver(solvers[index], static_cast<uint32>(index)); !added) {
                return added;
            }
        }

        for (const Name bone : rig.excludedBones) {
            if (bone == Name{}) {
                continue;
            }

            if (auto added = output_->excludedBones_.TryPushBack(bone); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    // 패키지의 대표 에셋은 이름이 비어 있으므로 에셋 id로 부른다.
    Result<void> NameOutput(ObjectHandle handle, const IkRig& rig) noexcept {
        if (auto named = assets_.GetName(access_, handle, output_->assetName_); !named) {
            return named;
        }

        if (!output_->assetName_.IsEmpty()) {
            return Result<void>::Success();
        }

        StringBuilder<RigIdTextBytes> text(allocator_);
        if (auto formatted = text.TryAppendFormat("{}", rig.Id()); !formatted) {
            return formatted;
        }

        return output_->assetName_.TryAssign(text.View());
    }

    Result<void> WarnIssues(const IkRig& rig) noexcept {
        Array<IkRigIssue> issues(allocator_);
        if (auto checked = CheckRig(assets_, access_, rig, issues); !checked) {
            return checked;
        }

        for (const IkRigIssue& issue : issues) {
            StringBuilder<IssuePlaceBytes> place(allocator_);
            AppendIssuePlace(issue, place);
            Log::Warning(LogIkRig, "IK Rig ({Asset}): {Problem} ({Place})", output_->AssetName(),
                         DescribeIkRigIssue(issue.kind), place.View());
        }

        return Result<void>::Success();
    }

    Result<void> AddGoals(Span<const IkRigGoal> goals) noexcept {
        for (usize index = 0; index < goals.Size(); ++index) {
            const IkRigGoal& goal = goals[index];
            if (goal.name == Name{} || goal.bone == Name{} || output_->FindGoal(goal.name) >= 0) {
                continue;
            }

            if (auto added = output_->goals_.TryPushBack(goal); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddSolver(ObjectHandle handle, uint32 index) noexcept {
        UniquePtr<IkSolver> solver;
        ErrorCode error = ErrorCode::None;
        auto read = ReadIkObject<IkSolverDefinition>(
            assets_, access_, handle, [&](const IkSolverDefinition& definition) noexcept {
                if (!definition.isEnabled) {
                    return Result<void>::Success();
                }

                auto made = definition.CreateSolver(allocator_);
                if (!made) {
                    error = made.Error();
                } else if (made.Value().Get() == nullptr) {
                    error = ErrorCode::NotFound;
                } else {
                    solver = Move(made.Value());
                }

                return Result<void>::Success();
            });
        if (!read && read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        if (error == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(error);
        }

        if (error != ErrorCode::None) {
            Log::Warning(LogIkRig,
                         "IK Rig ({Asset}): the solver can't be created: {Error} "
                         "(solvers[{Solver}])",
                         output_->AssetName(), ErrorCodeName(error), index);
        }

        // 읽지 못한 칸은 검사가 알렸다.
        if (!read || solver.Get() == nullptr) {
            return Result<void>::Success();
        }

        return output_->solvers_.TryPushBack(IkRigTemplate::Solver{index, Move(solver)});
    }

    ObjectRegistry& assets_;
    const ObjectAccessContext& access_;
    Allocator& allocator_;
    IkRigTemplate* output_ = nullptr;
};

Result<void> ValidateIkRig(ObjectRegistry& assets, const ObjectAccessContext& access,
                           ObjectHandle rig, Array<IkRigIssue>& out) noexcept {
    return ReadIkObject<IkRig>(assets, access, rig, [&](const IkRig& data) noexcept {
        return CheckRig(assets, access, data, out);
    });
}

Result<SharedPtr<const IkRigTemplate>> BuildIkRigTemplate(ObjectRegistry& assets,
                                                          const ObjectAccessContext& access,
                                                          ObjectHandle rig,
                                                          Allocator& allocator) noexcept {
    IkRigTemplateBuilder builder(assets, access, allocator);
    return builder.Build(rig);
}

} // namespace rocks
