#pragma once

#include <Meta/Annotations.h>
#include <StateTree/Execution/StateTreeScheduledTickHandle.h>

namespace rocks {

// StateTreeDelayTask의 매개변수와 진행 상태다(binding은 매개변수에만 닿는다).
ROCKS_STRUCT()
struct StateTreeDelayTaskInstanceData {
    ROCKS_GENERATED_BODY()

    // 기다릴 시간(초)이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter", Min = 0) float duration = 1.0f;
    // duration의 양쪽으로 이만큼까지 무작위로 늘거나 준다(초).
    ROCKS_PROPERTY(Edit, Category = "Parameter", Min = 0) float randomDeviation = 0.0f;
    // 참이면 전환이 나갈 때까지 끝나지 않는다. 시간은 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Parameter") bool runForever = false;

    // 남은 시간(초)이다. 들어갈 때 정한다.
    ROCKS_NATIVE() float remainingTime = 0.0f;
    // 남은 시간 뒤에 깨워 달라는 요청이다.
    ROCKS_NATIVE() StateTreeScheduledTickHandle scheduledTick;
};

} // namespace rocks
