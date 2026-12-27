#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <PoseRetarget/RetargetGoalStep.h>

namespace rocks::retarget_test {

// GoalProbe가 적고 읽는 것이다. step보다 오래 살아야 한다.
struct GoalProbeLog {
    // 거짓이면 까닭을 알리고 쉰다.
    bool binds = true;
    // MoveBones와 Finish의 답이다.
    bool moves = true;
    bool finishSucceeds = true;
    // Run이 모든 목표의 자리를 유한하지 않게 바꾼다.
    bool breaksGoals = false;
    uint32 boneMoves = 0;
    uint32 runs = 0;
    uint32 finishes = 0;
    uint32 forgets = 0;
    // 있으면 Run이 지금 목표를 적는다. 크기는 목표의 수보다 작지 않아야 한다.
    Array<RetargetGoal>* goals = nullptr;
};

// 목표를 고치지 않고, 부른 것만 세는 step이다.
//
//   GoalProbeLog probe;
//   scene.AddGoalStep(GoalProbe::Make(probe, scene.allocator));
class GoalProbe final : public RetargetGoalStep {
public:
    explicit GoalProbe(GoalProbeLog& log) noexcept : log_(log) {
    }

    static Result<UniquePtr<RetargetGoalStep>> Make(GoalProbeLog& log,
                                                    Allocator& allocator) noexcept;

    Result<UniquePtr<RetargetGoalStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetGoalBindContext& context) noexcept override;
    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override;
    bool MoveBones(RetargetFrame& frame, RetargetStepWork& work) const noexcept override;
    void Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept override;
    bool Finish(RetargetFrame& frame, Span<const RetargetGoal> goals,
                RetargetStepWork& work) const noexcept override;

private:
    GoalProbeLog& log_;
};

} // namespace rocks::retarget_test
