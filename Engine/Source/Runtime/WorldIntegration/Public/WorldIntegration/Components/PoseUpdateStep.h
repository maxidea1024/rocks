#pragma once

#include <WorldIntegration/Components/PoseUpdateMode.h>

namespace rocks {

// 스킨 메시가 Tick 한 번에 pose를 어떻게 할지다(Docs/Design/AnimationBudget 2.4절). 시간, 이벤트,
// root motion은 이 값과 상관없이 매 Tick 진행한다.
//
// 사용 예(세 프레임에 한 번 계산하고 보간한다. left는 다음 계산까지 남은 프레임이고 3, 2, 1을
// 되풀이한다):
//   PoseUpdateStep step;
//   step.mode = PoseUpdateMode::Interpolate;
//   step.evaluatesPose = left == 3;
//   step.blend = 1.0f / static_cast<float>(left);
//   SetPoseUpdateStep(step);
struct PoseUpdateStep {
    PoseUpdateMode mode = PoseUpdateMode::EveryFrame;
    // 이번 Tick에 pose를 계산한다. EveryFrame이면 참이어야 한다.
    bool evaluatesPose = true;
    // Interpolate에서 보이는 pose를 마지막으로 계산한 pose 쪽으로 옮기는 비율이다. 0보다 크고 1
    // 이하다. 1이면 바로 그 pose가 된다. 다른 방식에서는 1이어야 한다.
    float blend = 1.0f;

    // 위의 규칙에 맞는지다.
    constexpr bool IsValid() const noexcept {
        if (mode == PoseUpdateMode::Interpolate) {
            return blend > 0.0f && blend <= 1.0f;
        }

        return blend == 1.0f && (evaluatesPose || mode != PoseUpdateMode::EveryFrame);
    }
};

} // namespace rocks
