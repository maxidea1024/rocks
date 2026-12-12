#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>

namespace rocks {

class BtRuntimeTask;

// 배경에서 계속 도는 병렬 task 항목이다(UE FBehaviorTreeParallelTask — Docs/Design/AiRuntime
// 5.5절). composite(BtSimpleParallel)가 자식 task를 등록하면 instance 목록에 든다. 활성 노드가
// 아니어도 Tick·메시지·중단을 받는다.
struct BtParallelTask {
    const BtRuntimeTask* taskNode = nullptr;
    BtTaskStatus status = BtTaskStatus::Inactive;

    // 같음은 task 포인터다(UE operator==).
    bool operator==(const BtParallelTask& other) const noexcept {
        return taskNode == other.taskNode;
    }
};

} // namespace rocks
