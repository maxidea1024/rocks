#pragma once

namespace rocks {

// tick 간격을 쓰는 task·보조 노드의 special memory다(UE FBTTaskMemory·FBTAuxiliaryMemory —
// Docs/Design/AiRuntime 3.5절). 쓰는 곳은 AI2b 실행기다.
struct BtTickIntervalMemory {
    // 다음 tick까지 남은 시간(초)이다.
    float nextTickRemainingTime = 0.0f;
    // 건너뛴 tick 동안 모은 시간(초)이다.
    float accumulatedDeltaTime = 0.0f;
};

} // namespace rocks
