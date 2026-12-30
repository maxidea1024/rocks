// 재생성 뒤 Ai native handle 옮기기다(Docs/Design/EngineRuntime 41장 — ScriptRuntime 31장 32.63절
// c5d-D4·32.65절 c5d2-D1).
#include "AiLog.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Core/Diagnostics/Log.h>
#include <World/WorldTypes.h>

namespace rocks {

uint32 BehaviorTreeComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                       void* user) noexcept {
    const uint32 changed = RemapRegenerationHandle(blackboard_, remap, user);
    // 관찰 decorator의 blackboard 관찰자는 옛 blackboard와 함께 사라졌다 — 다시 거는 일은 decorator
    // hook이라 여기서 할 수 없다(ERD138).
    if (changed != 0 && IsRunning()) {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree #{Slot} blackboard was regenerated while the tree runs; "
                     "blackboard observers were lost (restart the tree)",
                     Handle().slot);
    }

    return changed + BrainComponent::RemapRegenerationHandles(remap, user);
}

uint32 BlackboardComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                     void* user) noexcept {
    const uint32 changed = RemapRegenerationHandle(brain_, remap, user);
    return changed + AiBlackboardBase::RemapRegenerationHandles(remap, user);
}

} // namespace rocks
