#pragma once

#include <StateTree/Execution/StateTreeTickReason.h>

namespace rocks {

// 자는 tree를 깨우라는 알림을 받는 쪽이다(UE FStateTreeExecutionExtension::ScheduleNextTick —
// Docs/Design/StateTree 9.13절). tree를 가진 컴포넌트가 구현하고
// StateTreeInstanceData::SetTickScheduler로 둔다. instance data보다 오래 살아야 한다.
class ROCKS_STATETREE_API StateTreeTickScheduler {
public:
    virtual ~StateTreeTickScheduler() noexcept = default;

    // 갱신 밖에서 할 일이 생겼다(event, 전환 요청, 끝난 상태 등). 다음 frame에 Tick을 부르게
    // 예약만 한다. 이 안에서 tree를 돌리거나 멈추지 않는다.
    virtual void ScheduleNextTick(StateTreeTickReason reason) noexcept = 0;
};

} // namespace rocks
