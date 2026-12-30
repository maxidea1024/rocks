#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>

namespace rocks {

// BtSimpleParallel의 instance memory다(UE FBTParallelMemory — Docs/Design/AiRuntime 5.2절).
// composite 기반 몫(지금·override 자식)은 special memory라 상속하지 않는다(AID17).
struct BtParallelMemory {
    // 마지막으로 자식을 고른 탐색 번호다(배경 트리에 실행할 task가 없을 때 무한 반복 막기).
    int32 lastSearchId = 0;
    // main task 결과다(composite 결과가 된다).
    BtNodeResult mainTaskResult = BtNodeResult::Failed;
    // main task가 병렬 task로 돈다.
    bool mainTaskIsActive = false;
    // main task가 끝났어도 배경 트리를 한 번 돌린다(WaitForBackground에서 main이 바로 성공).
    bool forceBackgroundTree = false;
    // main task를 다시 실행한다(SetChildOverride).
    bool repeatMainTask = false;
};

} // namespace rocks
