#pragma once

#include <Base/Types.h>

// 스프링과 진자를 늘 같은 간격으로 푼다(Docs/Design/ControlRig 14.2절).
namespace rocks::rig_nodes {

// 한 걸음의 시간(초)이다. UE의 값들이 60프레임을 기준으로 정해져 있어 그대로 옮겨 쓸 수 있다.
inline constexpr double RigStepSeconds = 1.0 / 60.0;

// 한 번 실행할 때 풀 걸음들이다.
struct RigStepPlan {
    // 넘는 시간은 버린다. 밀린 걸음이 이어지면 느린 기기가 더 느려진다.
    static constexpr uint32 MaxSteps = 30;

    uint32 count = 0;
    // 보일 값이 앞 걸음과 마지막 걸음 사이의 어디인지다.
    double shownRatio = 1.0;
    // 첫 걸음과 걸음마다의 입력이 앞 실행과 이번 실행 사이의 어디인지다.
    double firstInput = 1.0;
    double inputSpacing = 0.0;

    // step(0부터)이 끝나는 때의 입력이다. 0에서 1이다.
    double InputRatio(uint32 step) const noexcept;
};

// deltaSeconds를 걸음으로 나눈다. remaining은 아직 풀지 않은 시간이고 상태에 둔다.
//
// 사용 예:
//   const RigStepPlan plan = PlanSteps(context.DeltaSeconds(), state.remaining);
//   for (uint32 step = 0; step < plan.count; ++step) {
//       Solve(Lerp(state.input, input, plan.InputRatio(step)));
//   }
//   state.input = input;
//   Show(Lerp(before, now, plan.shownRatio));
RigStepPlan PlanSteps(double deltaSeconds, double& remaining) noexcept;

} // namespace rocks::rig_nodes
