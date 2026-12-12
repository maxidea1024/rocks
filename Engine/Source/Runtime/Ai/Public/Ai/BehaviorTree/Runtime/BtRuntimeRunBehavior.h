#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>

namespace rocks {

// BtTaskRunBehavior의 실행 노드다(UE UBTTask_RunBehavior — Docs/Design/AiRuntime 3.4절). 하위
// 트리는 같은 template 묶음 안 번호다(3.6절). 실행 동작(instance push)은 AI2d다.
class ROCKS_AI_API BtRuntimeRunBehavior final : public BtRuntimeTask {
public:
    explicit BtRuntimeRunBehavior(BtTemplateIndex subtree) noexcept : subtree_(subtree) {
    }

    // 하위 트리 template 번호다(참조가 비면 InvalidBtTemplateIndex).
    BtTemplateIndex SubtreeTemplate() const noexcept {
        return subtree_;
    }

private:
    BtTemplateIndex subtree_;
};

} // namespace rocks
