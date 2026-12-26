#include <Ai/Ai.module.generated.h>
#include <Ai/AiDistanceType.generated.h>
#include <Ai/AiModule.h>
#include <Ai/AiSystem.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/EqsTestSubsystem.h>
#include <Ai/Perception/AiPerceptionSystem.h>
#include <Ai/AiOptionFlag.generated.h>
#include <Ai/AiSettings.generated.h>
#include <Ai/AiSettings.h>
#include <Ai/BehaviorTree/BehaviorTree.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeDebugSubsystem.h>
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
#include <Ai/BehaviorTree/Decorators/BtDecoratorBlackboard.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorBlackboardBase.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorCheckGameplayTagsOnActor.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorCompareBlackboardEntries.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorConditionalLoop.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorConeCheck.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorCooldown.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorDoesPathExist.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorForceSuccess.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorIsAtLocation.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorIsBlackboardEntryOfClass.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorKeepInCone.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorLoop.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorLoopUntil.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorReachedMoveGoal.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorSetTagCooldown.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorTagCooldown.generated.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorTimeLimit.generated.h>
#include <Ai/BehaviorTree/Services/BtServiceBlackboardBase.generated.h>
#include <Ai/BehaviorTree/Services/BtServiceDefaultFocus.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskBlackboardBase.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskFinishWithResult.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskGameplayTaskBase.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskMakeNoise.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskMoveDirectlyToward.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskMoveTo.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskPlayAnimation.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskPlaySound.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRotateToFaceBlackboardEntry.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehavior.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskRunBehaviorDynamic.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueBool.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueClass.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueEnum.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueFloat.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueInt.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueName.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueObject.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueRotator.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueString.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueStruct.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetKeyValueVector.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskSetTagCooldown.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskWait.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskWaitBlackboardTime.generated.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.generated.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyClass.generated.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyEnum.generated.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.generated.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyInt.generated.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyName.generated.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyObject.generated.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyRotator.generated.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyString.generated.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyStruct.generated.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyVector.generated.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardData.generated.h>
#include <Ai/Blackboard/BlackboardEntry.generated.h>
#include <Ai/Blackboard/BlackboardKeySelector.generated.h>
#include <Ai/Blackboard/BlackboardKeyType.generated.h>
#include <Ai/Blackboard/BlackboardTypes.generated.h>
#include <Ai/Perception/AiPerceptionComponent.generated.h>
#include <Ai/Perception/AiPerceptionStimuliSourceComponent.generated.h>
#include <Ai/Perception/AiSenseAffiliationFilter.generated.h>
#include <Ai/Perception/AiSenseConfig.generated.h>
#include <Ai/Perception/AiSenseConfigDamage.generated.h>
#include <Ai/Perception/AiSenseConfigHearing.generated.h>
#include <Ai/Perception/AiSenseConfigPrediction.generated.h>
#include <Ai/Perception/AiSenseConfigSight.generated.h>
#include <Ai/Perception/AiSenseConfigTeam.generated.h>
#include <Ai/Perception/AiSenseConfigTouch.generated.h>
#include <Ai/Perception/AiSenseNotifyType.generated.h>
#include <Ai/Perception/IAiSightTarget.generated.h>
#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <GameplayDebugger/GameplayDebuggerCategoryOffer.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

#include "AiVariables.h"
#include "Debugger/AiDebuggerCategories.h"

namespace rocks {

namespace {

// Ai 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 시작 때 AI 시스템·지각·EQS World
// Subsystem을 World catalog에(Docs/Design/EngineRuntime 40장 ERD135), 게임플레이 디버거의 항목을 그
// 목록에 올리고(Docs/Design/AiRuntime 15장), AI 설정과 CVar는 HostSettings가
// 설정 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다(Docs/Design/AiRuntime
// 8.11절).
class AiModuleImplementation final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        if (auto settings = context.RegisterSettings<AiSettings>(); !settings) {
            return settings;
        }

        return ai_variables::Register(context);
    }

    // 이 모듈의 World Subsystem을 World catalog에 올린다(Docs/Design/EngineRuntime 40장
    // ERD135 — GameInstanceConfig::moduleSubsystems로 시작한 게임 World가 만든다).
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {
            AiSystem::Type(), AiPerceptionSystem::Type(), EnvQueryManager::Type(),
            EqsTestSubsystem::Type(), BehaviorTreeDebugSubsystem::Type()};
        if (auto offered = offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "Ai",
                                        Span<const WorldSubsystemType>(types));
            !offered) {
            return offered;
        }

        return debugger_.Offer(context.Services(), "Ai", detail::AiDebuggerCategories());
    }

    void Shutdown() noexcept override {
        debugger_.Withdraw();
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
    GameplayDebuggerCategoryOffer debugger_;
};

} // namespace

} // namespace rocks

// Ai 모듈의 진입점이다.
ROCKS_IMPLEMENT_MODULE(rocks::AiModuleImplementation, Ai)

namespace rocks {

Result<void> RegisterAiTypes(ModuleRegistration& registration) noexcept {
    return generated::Ai::RegisterModuleTypes(registration);
}

} // namespace rocks
