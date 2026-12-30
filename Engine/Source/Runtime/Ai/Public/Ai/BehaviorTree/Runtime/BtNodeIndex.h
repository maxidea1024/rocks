#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>

namespace rocks {

// 실행 instance 안 노드 위치다(UE FBTNodeIndex — Docs/Design/AiRuntime 4.2절). instance stack
// 번호와 그 instance template의 실행 순번이다. 기본값은 둘 다 무효다.
//
// 사용 예:
//   const BtNodeIndex task{instanceIndex, node.ExecutionIndex()};
//   if (search.state.searchEnd.IsSet() && !task.TakesPriorityOver(search.state.searchEnd)) { ... }
struct BtNodeIndex {
    // 우선순위가 앞서는지다(UE TakesPriorityOver): instance 번호가 작거나, 같으면 실행 순번이 작다.
    constexpr bool TakesPriorityOver(const BtNodeIndex& other) const noexcept {
        if (instanceIndex != other.instanceIndex) {
            return instanceIndex < other.instanceIndex;
        }

        return executionIndex < other.executionIndex;
    }

    // 위치가 정해졌는지다(UE IsSet — instance 번호만 본다).
    constexpr bool IsSet() const noexcept {
        return instanceIndex < InvalidBtExecutionIndex;
    }

    friend constexpr bool operator==(const BtNodeIndex&, const BtNodeIndex&) noexcept = default;

    uint16 instanceIndex = InvalidBtExecutionIndex;
    BtExecutionIndex executionIndex = InvalidBtExecutionIndex;
};

} // namespace rocks
