#pragma once

#include "AnimationBudgetMember.h"
#include "AnimationBudgetPresence.h"

#include <AnimationBudget/AnimationBudgetPriority.h>
#include <Base/Types.h>

namespace rocks {

// 배분기가 보는 묶음 하나다(UE FAnimBudgetAllocatorComponentData). leader pose로 이어진 컴포넌트가
// 한 묶음이고, 따로 있는 컴포넌트는 혼자인 묶음이다. 위쪽은 부르는 쪽이 배분마다 채우는 입력,
// 가운데는 배분기가 프레임 사이에 지니는 상태, 아래는 이번 프레임의 결과다.
//
//   entry.BeginGather();
//   entry.Gather(leader);
//   entry.Gather(follower);
struct ROCKS_ANIMATIONBUDGET_API AnimationBudgetEntry {
    // --- 입력 ---
    AnimationBudgetPriority priority;
    AnimationBudgetPresence presence = AnimationBudgetPresence::Absent;
    // 묶음이 pose를 한 번 계산하는 데 드는 시간이다(ms). 아직 재지 않았으면 isMeasured가 거짓이다.
    float costMs = 0.0f;
    bool isMeasured = false;
    // 간격과 상관없이 이번에 계산한다. 배분기가 계산을 정하면 거짓으로 되돌린다.
    bool poseRequested = true;
    // 일을 줄이라는 알림을 듣는 곳이 있다.
    bool canReduceWork = false;
    // 묶음의 번호다(비어 있는 가장 작은 수). 계산할 프레임을 흩고, 중요도가 같을 때 차례를 정한다.
    uint32 frameOffset = 0;

    // --- 상태 ---
    int32 rate = 1;
    int32 desiredRate = 1;
    bool interpolates = false;
    bool desiredInterpolates = false;
    // 간격을 다시 바꾸기까지 남은 프레임이다. 음수면 바꿀 수 있다.
    int32 stateChangeWait = -1;
    // 지난 배분에서 화면에 있었다.
    bool wasOnScreen = false;
    // 일을 줄인 채다. 부르는 쪽이 앞의 값과 견줘 알린다.
    bool reducedWork = false;
    // 줄이면 안 되는 것을 급해서 줄였다.
    bool reducedInEmergency = false;

    // --- 결과 ---
    // 배분에 들었다.
    bool isPlanned = false;
    bool evaluatesPose = false;
    // 앞의 pose에서 이어지지 않는다. 바로 보이고, 그동안의 움직임을 모션 벡터에 넣지 않는다.
    bool startsFresh = false;
    float blend = 1.0f;

    // 입력을 묶음이 비었을 때로 되돌린다. 번호, 상태, 아직 들어주지 못한 poseRequested는 그대로다.
    void BeginGather() noexcept;

    // 컴포넌트 하나를 묶음의 입력에 모은다(2.1절의 표).
    void Gather(const AnimationBudgetMember& member) noexcept;
};

} // namespace rocks
