#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeNodeValue.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeStepFlow.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeStepInfo.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>

namespace rocks {

// 단계에 쌓여 있던 트리 하나다(UE FBehaviorTreeDebuggerInstance — Docs/Design/AiRuntime 17.1절).
struct BehaviorTreeStepTree {
    explicit BehaviorTreeStepTree(Allocator& allocator) noexcept
        : activePath(allocator), activeNodes(allocator), flow(allocator), values(allocator) {
    }

    // 활성 노드가 있다(UE IsValid).
    bool IsActive() const noexcept {
        return !activePath.IsEmpty();
    }

    // 늘 있다.
    SharedPtr<const BehaviorTreeStepInfo> info;
    // 이 단계에서 떠난 하위 트리다. 활성 노드가 없다.
    bool hasLeft = false;
    // 활성 노드에서 뿌리까지다.
    Array<BtExecutionIndex> activePath;
    // 활성 decorator와 service, 그 뒤에 병렬 task다.
    Array<BtExecutionIndex> activeNodes;
    // 요청이 앞에, 탐색이 뒤에 온다. 활성 경로에 든 노드의 탐색 결과는 없다.
    Array<BehaviorTreeStepFlow> flow;
    // 값이 있는 노드만, 실행 순번 순이다.
    Array<BehaviorTreeNodeValue> values;
};

} // namespace rocks
