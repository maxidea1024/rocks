#include "../../IkRig/Tests/IkTestRig.h"
#include "RetargetIkScene.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::retarget_test {

namespace {

constexpr usize GoalNameBytes = 32;

} // namespace

IkScene::IkScene(uint64 seed, const PelvisRetargetSettings& pelvis, float chainRotation) noexcept
    : random(seed), before(allocator), goals(allocator), chainSettings(allocator),
      goalSteps(allocator), solvers(allocator) {
    const BodyShape from{.axes = &random, .lengths = &random};
    const BodyShape to{.size = static_cast<float>(0.5 + random.NextDouble01()),
                       .axes = &random,
                       .lengths = &random};
    FillBody(source, from);
    FillBody(target, to);
    AddBodyChains(*this, from, to);
    AddPelvis(pelvis);
    RetargetChainSettings chains;
    chains.rotationAlpha = chainRotation;
    AddChainsWith(chains);
}

void IkScene::TurnRetargetPoses() noexcept {
    for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
        const TestSkeleton& skeleton = side == RetargetSide::Source ? source : target;
        for (uint32 bone = 1; bone < skeleton.Count(); ++bone) {
            ready = ready &&
                    Rig(side)
                        .pose.rotations
                        .TryPushBack({skeleton.boneNames[bone], ik_test::RandomRotation(random)})
                        .IsOk();
        }
    }
}

void IkScene::NameGoal(StringView chain, StringView goal) noexcept {
    const Name name = Intern(chain);
    bool isFound = false;
    for (IkRigChain& listed : Rig(RetargetSide::Target).chains) {
        if (listed.name == name) {
            listed.goal = Intern(goal);
            isFound = true;
        }
    }

    ready = ready && isFound;
}

void IkScene::AddGoal(StringView chain, StringView goal, StringView bone) noexcept {
    IkRigGoal made;
    made.name = Intern(goal);
    made.bone = Intern(bone);
    ready = ready && goals.TryPushBack(made).IsOk();
    NameGoal(chain, goal);
}

void IkScene::AddLimbGoals() noexcept {
    for (const Limb& limb : Limbs) {
        StringBuilder<GoalNameBytes> name(allocator);
        name.AppendFormat("goal_{}", limb.chain);
        AddGoal(limb.chain, name.View(), limb.end);
    }
}

void IkScene::AddGoalStep(Result<UniquePtr<RetargetGoalStep>> step, int32 lodLimit) noexcept {
    ready = ready && step.IsOk();
    if (step) {
        ready = ready && goalSteps
                             .TryPushBack({static_cast<uint32>(goalSteps.Size()), lodLimit,
                                           Move(step.Value())})
                             .IsOk();
    }
}

UniquePtr<RetargetStep> IkScene::MakeIkStep() noexcept {
    if (solvers.IsEmpty()) {
        auto solver = UniquePtr<ReachSolver>::TryMake(allocator, reach);
        ready = ready && solver.IsOk() &&
                solvers.TryPushBack(IkRigTemplate::Solver{3, Move(solver.Value())}).IsOk();
    }

    auto rig = IkRigTemplate::Make(goals.View(), Move(solvers), allocator);
    ready = ready && rig.IsOk();
    if (!ready) {
        return {};
    }

    auto step =
        IkRetargetStep::Make(chainSettings.View(), Move(rig.Value()), Move(goalSteps), allocator);
    ready = step.IsOk();
    return step ? Move(step.Value()) : UniquePtr<RetargetStep>();
}

bool IkScene::BindWithIk() noexcept {
    ready = ready && before.TryResize(target.Count()).IsOk();
    seen.pose = &before;
    AddStep(ProbeStep::Make(seen, allocator));
    AddStep(MakeIkStep());
    return Bind();
}

void IkScene::PoseSource() noexcept {
    source.ResetPose();
    PoseBody(source, random, 0.8, 20.0);
}

} // namespace rocks::retarget_test
