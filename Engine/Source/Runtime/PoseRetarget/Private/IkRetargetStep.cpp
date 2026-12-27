#include "GoalChainBinding.h"
#include "GoalSettingValues.h"
#include "IkRetargetStep.h"
#include "StepDrivers.h"
#include "StepMemory.h"

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/Move.h>
#include <IkRig/IkGoal.h>
#include <IkRig/IkMath.h>
#include <Object/Object.h>
#include <PoseRetarget/RetargetDrivenCopy.h>
#include <PoseRetarget/RetargetIkChainSettings.generated.h>

namespace rocks {

namespace {

using IkDriven = RetargetDrivenCopy<RetargetNoSettings, RetargetIkChainSettings>;

bool PrepareIkChain(RetargetIkChainSettings& settings) noexcept {
    return goal_settings::ClampAlphas({&settings.positionAlpha, &settings.rotationAlpha,
                                       &settings.goalPositionAlpha, &settings.goalRotationAlpha});
}

// 목표의 번호다. 없으면 −1이다.
int32 FindGoalBone(Span<const IkGoalBone> goals, Name goal) noexcept {
    for (usize index = 0; index < goals.Size(); ++index) {
        if (goals[index].goal == goal) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

} // namespace

IkRetargetStep::IkRetargetStep(SharedPtr<const IkRigTemplate> rig, Array<GoalStep> steps,
                               Allocator& allocator) noexcept
    : allocator_(&allocator), rig_(Move(rig)), settings_(allocator), steps_(Move(steps)),
      chains_(allocator), chainSettings_(allocator) {
}

Result<UniquePtr<RetargetStep>> IkRetargetStep::Make(Span<const RetargetIkChainSettings> settings,
                                                     SharedPtr<const IkRigTemplate> rig,
                                                     Array<GoalStep> steps,
                                                     Allocator& allocator) noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    ROCKS_ASSERT(rig.Get() != nullptr);
    for (const GoalStep& entry : steps) {
        ROCKS_ASSERT(entry.step.Get() != nullptr);
    }

    auto made = UniquePtr<IkRetargetStep>::TryMake(allocator, Move(rig), Move(steps), allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    if (auto copied = made.Value()->settings_.TryAppend(settings); !copied) {
        return Made::Failure(copied.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetStep>> IkRetargetStep::CloneUnbound(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetStep>>;
    Array<GoalStep> steps(allocator);
    for (const GoalStep& entry : steps_) {
        auto cloned = entry.step->CloneUnbound(allocator);
        if (!cloned) {
            return Made::Failure(cloned.Error());
        }

        ROCKS_ASSERT(cloned.Value().Get() != nullptr);
        if (auto added = steps.TryPushBack(
                GoalStep{entry.index, entry.lodLimit, Move(cloned.Value()), entry.drivers});
            !added) {
            return Made::Failure(added.Error());
        }
    }

    return Make(settings_.View(), rig_, Move(steps), allocator);
}

Result<bool> IkRetargetStep::Bind(RetargetBindContext& context) noexcept {
    if (auto bound = BindRig(context); !bound) {
        return Result<bool>::Failure(bound.Error());
    }

    if (binding_->GoalBones().IsEmpty()) {
        context.Report(RetargetBindIssue::Kind::NoGoals);
        return Result<bool>::Success(false);
    }

    if (auto bound = BindChains(context); !bound) {
        return Result<bool>::Failure(bound.Error());
    }

    if (auto bound = BindGoalSteps(context); !bound) {
        return Result<bool>::Failure(bound.Error());
    }

    return Result<bool>::Success(true);
}

Result<void> IkRetargetStep::BindRig(RetargetBindContext& context) noexcept {
    auto bound = context.ShareIkRig(rig_);
    if (!bound) {
        return Result<void>::Failure(bound.Error());
    }

    binding_ = Move(bound.Value());
    for (const IkRigBindIssue& found : binding_->Issues()) {
        RetargetBindIssue issue;
        issue.kind = RetargetBindIssue::Kind::IkRig;
        issue.name = found.name;
        issue.isResting = found.isResting;
        issue.ikIssue = found.issue;
        issue.ikSolver =
            found.solver == IkRigBindIssue::NoSolver ? RetargetBindIssue::NoStep : found.solver;
        context.Report(issue);
    }

    return Result<void>::Success();
}

Result<void> IkRetargetStep::BindChains(RetargetBindContext& context) noexcept {
    const Span<const IkGoalBone> goalBones = binding_->GoalBones();
    for (const RetargetChainPair& pair : context.ChainPairs()) {
        const RetargetChain& target = context.Target().Chains()[pair.target];
        const Name name = target.ChainName();
        // 목표를 적지 않은 사슬은 잘못이 아니다.
        if (target.Goal() == Name{}) {
            continue;
        }

        const int32 goal = FindGoalBone(goalBones, target.Goal());
        if (goal < 0) {
            context.Report(RetargetBindIssue::Kind::MissingGoal, target.Goal());
            continue;
        }

        RetargetIkChainSettings settings;
        if (const RetargetIkChainSettings* const listed = FindChainSettings(settings_, name);
            listed != nullptr) {
            settings = *listed;
        }

        // 쓰지 못하는 설정의 사슬도 목표는 끈다. 남겨 두면 본의 자리에 붙들린다.
        if (!PrepareIkChain(settings)) {
            context.Report(RetargetBindIssue::Kind::InvalidSetting, name);
            settings = {};
            settings.isEnabled = false;
        }

        const RetargetGoalChain chain(context.Source(), context.Target(), pair,
                                      static_cast<uint32>(goal));
        if (goalBones[static_cast<usize>(goal)].bone != target.Bones().Last()) {
            context.Report(RetargetBindIssue::Kind::GoalNotOnChainEnd, name);
        }

        if (!chain.HasBasePosition()) {
            context.Report(RetargetBindIssue::Kind::ShortChain, name);
        }

        if (auto added = chains_.TryPushBack(chain); !added) {
            return added;
        }

        if (auto added = chainSettings_.TryPushBack(settings); !added) {
            return added;
        }
    }

    for (const RetargetIkChainSettings& settings : settings_) {
        bool drivesGoal = false;
        for (const RetargetGoalChain& chain : chains_) {
            drivesGoal = drivesGoal || chain.Target().ChainName() == settings.chain;
        }

        if (!drivesGoal) {
            context.Report(RetargetBindIssue::Kind::ChainWithoutGoal, settings.chain);
        }
    }

    return Result<void>::Success();
}

Result<void> IkRetargetStep::BindGoalSteps(RetargetBindContext& context) noexcept {
    Array<GoalStep> running(*allocator_);
    for (GoalStep& entry : steps_) {
        const usize firstIssue = context.IssueCount();
        RetargetGoalBindContext goalContext(context, chains_.View(), binding_->GoalBones(),
                                            entry.index, entry.drivers.Get());
        auto bound = entry.step->Bind(goalContext);
        if (!bound) {
            return Result<void>::Failure(bound.Error());
        }

        if (!bound.Value()) {
            context.MarkResting(firstIssue);
            continue;
        }

        if (auto added = running.TryPushBack(Move(entry)); !added) {
            return added;
        }
    }

    steps_ = Move(running);
    return Result<void>::Success();
}

Result<UniquePtr<RetargetStepWork>>
IkRetargetStep::CreateWork(Allocator& allocator) const noexcept {
    using Made = Result<UniquePtr<RetargetStepWork>>;
    auto made = UniquePtr<IkRetargetWork>::TryMake(allocator, allocator);
    if (!made) {
        return Made::Failure(made.Error());
    }

    IkRetargetWork& work = *made.Value();
    if (auto bound = work.state.Bind(binding_); !bound) {
        return Made::Failure(bound.Error());
    }

    if (auto sized = work.goals.TryResize(binding_->GoalBones().Size()); !sized) {
        return Made::Failure(sized.Error());
    }

    for (const GoalStep& entry : steps_) {
        auto stepWork = retarget_detail::CreateStepWork(entry, allocator);
        if (!stepWork) {
            return Made::Failure(stepWork.Error());
        }

        if (auto added = work.stepWorks.TryPushBack(Move(stepWork.Value())); !added) {
            return Made::Failure(added.Error());
        }
    }

    if (auto sized = work.isRunning.TryResize(steps_.Size()); !sized) {
        return Made::Failure(sized.Error());
    }

    return Made::Success(Move(made.Value()));
}

Result<UniquePtr<RetargetDrivenSettings>>
IkRetargetStep::CreateDrivenSettings(Allocator& allocator) const noexcept {
    return IkDriven::Make({}, nullptr, chainSettings_, PrepareIkChain, allocator);
}

bool IkRetargetStep::Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept {
    IkRetargetWork& own = static_cast<IkRetargetWork&>(work);
    for (usize index = 0; index < steps_.Size(); ++index) {
        own.isRunning[index] =
            retarget_detail::PrepareStepWork(steps_[index], frame, *own.stepWorks[index]);
    }

    own.lod = frame.lod;
    own.isSolved = frame.isIkEnabled;
    const bool isMoved = MoveGoalBones(frame, own);
    if (!frame.isIkEnabled) {
        // 쉬는 동안의 움직임을 보지 못했으므로, 다시 풀 때는 새로 시작한다.
        if (frame.deltaSeconds > 0.0) {
            own.Forget();
        }

        return isMoved;
    }

    RetargetGoalFrame goalFrame{.source = frame.source,
                                .target = frame.target,
                                .pelvis = frame.pelvis,
                                .goals = own.goals.View(),
                                .deltaSeconds = frame.deltaSeconds,
                                .curves = frame.curves,
                                .componentMotion = frame.componentMotion};
    MakeGoals(goalFrame, own);
    for (usize index = 0; index < steps_.Size(); ++index) {
        if (own.isRunning[index]) {
            steps_[index].step->Run(goalFrame, *own.stepWorks[index]);
        }
    }

    if (frame.missingCurve == Name{}) {
        frame.missingCurve = goalFrame.missingCurve;
    }

    for (usize index = 0; index < chains_.Size(); ++index) {
        const RetargetIkChainSettings& settings =
            IkDriven::RowOf(own, index, chainSettings_[index]);
        if (settings.overridesGoalAlpha) {
            RetargetGoal& goal = own.goals[chains_[index].GoalIndex()];
            goal.positionAlpha = settings.goalPositionAlpha;
            goal.rotationAlpha = settings.goalRotationAlpha;
        }
    }

    const bool isSolved = Solve(frame, own);
    return FinishGoalSteps(frame, own) && isSolved && isMoved;
}

Result<void> IkRetargetStep::Describe(const RetargetStepWork& work, uint32 index,
                                      RetargetRunInfo& out) const noexcept {
    const IkRetargetWork& own = static_cast<const IkRetargetWork&>(work);
    if (!own.isSolved) {
        auto added =
            out.resting.TryPushBack({.step = index, .reason = RetargetRunInfo::RestReason::IkOff});
        if (!added) {
            return added;
        }
    }

    for (usize step = 0; step < steps_.Size(); ++step) {
        if (own.isRunning[step]) {
            continue;
        }

        auto added = out.resting.TryPushBack(
            {.step = index,
             .goalStep = steps_[step].index,
             .reason = retarget_detail::RestReasonOf(own.lod, steps_[step].lodLimit)});
        if (!added) {
            return added;
        }
    }

    if (!own.isSolved) {
        return Result<void>::Success();
    }

    const usize first = out.goals.Size();
    const Span<const IkGoalBone> bones = binding_->GoalBones();
    for (usize goal = 0; goal < bones.Size(); ++goal) {
        const RetargetGoal& made = own.goals[goal];
        auto added = out.goals.TryPushBack({.name = bones[goal].goal,
                                            .chain = Name{},
                                            .bone = bones[goal].bone,
                                            .step = index,
                                            .position = made.position,
                                            .rotation = made.rotation,
                                            .isEnabled = made.isEnabled});
        if (!added) {
            return added;
        }
    }

    const Span<RetargetRunInfo::Goal> goals = out.goals.View().Slice(first, bones.Size());
    for (const RetargetGoalChain& chain : chains_) {
        goals[chain.GoalIndex()].chain = chain.Target().ChainName();
    }

    for (usize step = 0; step < steps_.Size(); ++step) {
        if (own.isRunning[step]) {
            steps_[step].step->Describe(*own.stepWorks[step], goals);
        }
    }

    return Result<void>::Success();
}

const void* IkRetargetStep::MemoryKind() const noexcept {
    return NativeTypeKey<IkRetargetStep>();
}

void IkRetargetStep::CarryMemory(const RetargetStep& before, RetargetStepWork& beforeWork,
                                 RetargetStepWork& work) const noexcept {
    const IkRetargetStep& old = static_cast<const IkRetargetStep&>(before);
    IkRetargetWork& oldWork = static_cast<IkRetargetWork&>(beforeWork);
    IkRetargetWork& own = static_cast<IkRetargetWork&>(work);
    // 솔버의 작업 메모리는 연결한 솔버의 것이다.
    if (old.binding_.Get() == binding_.Get()) {
        own.state = Move(oldWork.state);
    }

    CarryStepMemory(old.steps_.View(), oldWork.stepWorks, steps_.View(), own.stepWorks);
}

bool IkRetargetStep::MoveGoalBones(RetargetFrame& frame, IkRetargetWork& work) const noexcept {
    bool isMoved = true;
    for (usize index = 0; index < steps_.Size(); ++index) {
        if (work.isRunning[index]) {
            isMoved = steps_[index].step->MoveBones(frame, *work.stepWorks[index]) && isMoved;
        }
    }

    return isMoved;
}

bool IkRetargetStep::FinishGoalSteps(RetargetFrame& frame, IkRetargetWork& work) const noexcept {
    bool isMoved = true;
    for (usize index = 0; index < steps_.Size(); ++index) {
        if (work.isRunning[index]) {
            isMoved =
                steps_[index].step->Finish(frame, work.goals.View(), *work.stepWorks[index]) &&
                isMoved;
        }
    }

    return isMoved;
}

void IkRetargetStep::MakeGoals(RetargetGoalFrame& frame,
                               const IkRetargetWork& work) const noexcept {
    const Span<const IkGoalBone> bones = binding_->GoalBones();
    for (usize index = 0; index < bones.Size(); ++index) {
        RetargetGoal& goal = frame.goals[index];
        goal = {};
        if (frame.target.IsEvaluated(bones[index].bone)) {
            const Transform3d& bone = frame.target.Component(bones[index].bone);
            goal.position = bone.translation;
            goal.rotation = bone.rotation;
            goal.isEnabled = true;
        }
    }

    for (usize index = 0; index < chains_.Size(); ++index) {
        const RetargetGoalChain& chain = chains_[index];
        const RetargetIkChainSettings& settings =
            IkDriven::RowOf(work, index, chainSettings_[index]);
        RetargetGoal& goal = frame.goals[chain.GoalIndex()];
        if (!settings.isEnabled || !frame.target.IsEvaluated(chain.Target().Bones()[0])) {
            goal.isEnabled = false;
        }

        if (!goal.isEnabled || !chain.HasBasePosition()) {
            continue;
        }

        goal.position = Lerp(goal.position, chain.BasePosition(frame),
                             static_cast<double>(settings.positionAlpha));
        goal.rotation = ik_math::BlendRotation(goal.rotation, chain.BaseRotation(frame),
                                               static_cast<double>(settings.rotationAlpha));
    }
}

bool IkRetargetStep::Solve(RetargetFrame& frame, IkRetargetWork& work) const noexcept {
    const Span<const IkGoalBone> bones = binding_->GoalBones();
    bool isMoved = true;
    for (usize index = 0; index < bones.Size(); ++index) {
        const RetargetGoal& made = work.goals[index];
        IkGoal goal;
        goal.name = bones[index].goal;
        goal.position = made.position;
        goal.rotation = made.rotation;
        goal.positionAlpha = made.positionAlpha;
        goal.rotationAlpha = made.rotationAlpha;
        goal.isEnabled = made.isEnabled;
        if (!work.state.SetGoal(goal)) {
            // 유한하지 않은 목표다. 앞 프레임의 값을 쓰지 않도록 본의 자리로 돌린다.
            (void)work.state.ClearGoal(goal.name);
            isMoved = false;
        }
    }

    const IkRigSolveResult result = work.state.Solve(
        {.componentToWorld = Transform3d::Identity(), .updatesMemory = frame.deltaSeconds > 0.0},
        frame.target);
    return result.rejectedSolver == IkRigSolveResult::NoSolver && isMoved;
}

} // namespace rocks
