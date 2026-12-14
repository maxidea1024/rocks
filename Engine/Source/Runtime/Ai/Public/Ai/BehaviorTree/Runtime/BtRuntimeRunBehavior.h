#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>

namespace rocks {

// BtTaskRunBehavior의 실행 노드다(UE UBTTask_RunBehavior — Docs/Design/AiRuntime 3.4절·6.2절).
// 하위 트리는 자기 template 묶음 안 번호다(3.6절). 실행하면 하위 트리를 새 instance로 올리고
// InProgress다. 하위 트리가 끝나면 탐색이 그 결과로 부모 composite를 잇는다.
class ROCKS_AI_API BtRuntimeRunBehavior final : public BtRuntimeTask {
public:
    explicit BtRuntimeRunBehavior(BtTemplateIndex subtree) noexcept : subtree_(subtree) {
    }

    // 하위 트리 template 번호다(참조가 비면 InvalidBtTemplateIndex).
    BtTemplateIndex SubtreeTemplate() const noexcept {
        return subtree_;
    }

    // 하위 트리를 push한다(UE ExecuteTask). 번호가 비면 Error 로그 뒤 Failed, push 실패(원인은
    // PushInstance가 로그)도 Failed다.
    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;

private:
    BtTemplateIndex subtree_;
};

} // namespace rocks
