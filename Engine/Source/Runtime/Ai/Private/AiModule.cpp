#include <Ai/Ai.module.generated.h>
#include <Ai/AiModule.h>
#include <Ai/AiOptionFlag.generated.h>
#include <Ai/BehaviorTree/BehaviorTree.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeTypes.generated.h>
#include <Ai/BehaviorTree/BtAuxiliaryNode.generated.h>
#include <Ai/BehaviorTree/BtCompositeNode.generated.h>
#include <Ai/BehaviorTree/BtDecorator.generated.h>
#include <Ai/BehaviorTree/BtDecoratorLogic.generated.h>
#include <Ai/BehaviorTree/BtNode.generated.h>
#include <Ai/BehaviorTree/BtService.generated.h>
#include <Ai/BehaviorTree/BtTaskNode.generated.h>
#include <Ai/BehaviorTree/Composites/BtSelector.generated.h>
#include <Ai/BehaviorTree/Composites/BtSequence.generated.h>
#include <Ai/BehaviorTree/Composites/BtSimpleParallel.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehaviorDynamic.generated.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardData.generated.h>
#include <Ai/Blackboard/BlackboardEntry.generated.h>
#include <Ai/Blackboard/BlackboardKeySelector.generated.h>
#include <Ai/Blackboard/BlackboardKeyType.generated.h>
#include <Ai/Blackboard/BlackboardTypes.generated.h>
#include <Core/Module/ModuleEntry.h>

// Ai 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, Ai)

namespace rocks {

Result<void> RegisterAiTypes(ModuleRegistration& registration) noexcept {
    return generated::Ai::RegisterModuleTypes(registration);
}

} // namespace rocks
