#include "../AiLog.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeRunBehavior.h>

// 정적 하위 트리 task다(UE UBTTask_RunBehavior — Docs/Design/AiRuntime 6.2절).
namespace rocks {

BtNodeResult BtRuntimeRunBehavior::ExecuteTask(BehaviorTreeComponent& owner,
                                               uint8* memory) const noexcept {
    (void)memory;
    if (subtree_ == InvalidBtTemplateIndex) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) task ({Node}) is missing its behavior "
                   "asset",
                   OwnerTemplate().AssetName(), NodeName());
        return BtNodeResult::Failed;
    }

    // 실행하는 task는 활성 instance에 있다.
    const int32 instance = static_cast<int32>(owner.ActiveInstanceIndex());
    return owner.PushInstance(owner.InstanceTemplates(instance), subtree_, this)
               ? BtNodeResult::InProgress
               : BtNodeResult::Failed;
}

} // namespace rocks
