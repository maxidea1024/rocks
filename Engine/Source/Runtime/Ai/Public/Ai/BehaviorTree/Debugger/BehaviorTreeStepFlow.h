#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Base/Types.h>

namespace rocks {

// 앞 단계에서 이 단계까지 노드 하나를 거친 방식이다(UE FNodeFlowData — Docs/Design/AiRuntime
// 17.1절).
enum class BehaviorTreeStepFlowKind : uint8 {
    // 실패했거나 decorator가 막았다.
    Failed,
    Passed,
    // 탐색을 일으킨 요청이다.
    Trigger,
    // 더 앞선 일이 있거나 decorator가 막아서 버린 요청이다.
    DiscardedTrigger
};

struct BehaviorTreeStepFlow {
    BtExecutionIndex node = InvalidBtExecutionIndex;
    BehaviorTreeStepFlowKind kind = BehaviorTreeStepFlowKind::Failed;

    bool operator==(const BehaviorTreeStepFlow&) const noexcept = default;

    bool IsRequest() const noexcept {
        return kind == BehaviorTreeStepFlowKind::Trigger ||
               kind == BehaviorTreeStepFlowKind::DiscardedTrigger;
    }
};

} // namespace rocks
