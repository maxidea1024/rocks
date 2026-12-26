#pragma once

#include "AnimationBudgetPresence.h"

#include <AnimationBudget/AnimationBudgetPriority.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>

namespace rocks {

// 배분기가 보는 컴포넌트 하나다(UE FAnimBudgetAllocatorComponentData). 위쪽은 부르는 쪽이 배분마다
// 채우는 입력, 가운데는 배분기가 프레임 사이에 지니는 상태, 아래는 이번 프레임의 결과다.
struct AnimationBudgetEntry {
    static constexpr uint32 NoLeader = NumericLimits<uint32>::Max();

    // --- 입력 ---
    AnimationBudgetPriority priority;
    AnimationBudgetPresence presence = AnimationBudgetPresence::Absent;
    // 함께 움직이는 묶음의 leader다(목록의 번호). leader 자신은 NoLeader여야 하고, 묶음의
    // presence는 모두 같아야 한다.
    uint32 leader = NoLeader;
    // 마지막으로 pose를 계산한 Tick의 시간이다(ms). 아직 재지 않았으면 isMeasured가 거짓이다.
    float costMs = 0.0f;
    bool isMeasured = false;
    // 간격과 상관없이 이번에 계산한다. 배분기가 계산을 정하면 거짓으로 되돌린다.
    bool poseRequested = true;
    // 일을 줄이라는 알림을 듣는 곳이 있다.
    bool canReduceWork = false;
    // 등록할 때마다 1씩 느는 번호다. 계산할 프레임을 흩고, 중요도가 같을 때 차례를 정한다.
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
    // 화면 밖이라서, 또는 급해서 줄였다.
    bool reducedOffScreen = false;
    bool reducedInEmergency = false;

    // --- 결과 ---
    // 배분에 들었다.
    bool isPlanned = false;
    bool evaluatesPose = false;
    float blend = 1.0f;
};

} // namespace rocks
