#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <AiTestFixtures/TestEventLog.h>
#include <Core/Text/Name.h>
#include <Gameplay/Ai/AiRequestId.h>

namespace rocks {

class BehaviorTreeComponent;
class BtRuntimeTask;

} // namespace rocks

namespace rocks::ai_fixture {

// 시험 노드 하나의 조종 값이다(Docs/Design/AiRuntime 4.13절). 시험이 실행 중에 바꾼다. 조종 값이
// 없는 노드는 기본값처럼 움직인다(task 성공, 중단 Aborted, 조건 참).
struct TestNodeControl {
    StringView NodeName() const noexcept {
        return StringView(name, nameLength);
    }

    char name[TestEventLog::NameCapacity]{};
    usize nameLength = 0;
    // ExecuteTask 결과다(InProgress면 latent task).
    BtNodeResult result = BtNodeResult::Succeeded;
    // AbortTask 결과다(InProgress면 latent 중단).
    BtNodeResult abortResult = BtNodeResult::Aborted;
    // decorator 조건 값이다(반전 전).
    bool condition = true;
    // 참이면 ExecuteTask가 waitMessage를 기다리고 InProgress를 돌려준다(abortResult가 InProgress면
    // AbortTask도 다시 기다린다).
    bool waitForMessage = false;
    Name waitMessage;
    AiRequestId waitRequestId = AiRequestId::Invalid();
    // 참이면 활성 task의 TickTask가 tickResult로 FinishLatentTask를 부른다.
    bool finishOnTick = false;
    BtNodeResult tickResult = BtNodeResult::Succeeded;
    // 0보다 크면 TickTask가 다음 tick까지 남은 시간(초)을 이 값으로 둔다(tick 간격 task).
    float tickInterval = 0.0f;
    // 참이면 중단 중 task의 TickTask가 FinishLatentAbort를 부른다.
    bool finishAbortOnTick = false;
    // 참이면 ExecuteTask가 StopTree(Safe)를 부른다(branch action 미루기 시험).
    bool stopOnExecute = false;
    // 참이면 ExecuteTask가 PauseLogic을 부른다(실행 기록 시험).
    bool pauseOnExecute = false;
    // 있으면 ExecuteTask가 executeContext와 함께 부른다. 실행 중에 듣는 쪽이나 트리를 바꾸는
    // 시험이 쓴다. context는 task가 도는 동안 살아 있어야 한다.
    void (*onExecute)(const BtRuntimeTask& task, BehaviorTreeComponent& owner,
                      void* context) noexcept = nullptr;
    void* executeContext = nullptr;
    // 참이면 decorator의 조건 계산과 service의 OnSearchStart가 StopTree(Safe)나 Cleanup을 부른다
    // (탐색 콜백에서 미루기 시험).
    bool stopInSearch = false;
    bool cleanupInSearch = false;
    // 참이면 ExecuteTask가 RequestExecution(requestResult)를 부른다(branch action 미루기 시험).
    bool requestOnExecute = false;
    BtNodeResult requestResult = BtNodeResult::Failed;
    // 참이면 decorator의 TickNode·OnBecomeRelevant가 ConditionalFlowAbort(flowAbortRequest)를
    // 부른다(관찰자 중단 시험 — Docs/Design/AiRuntime 5.8절).
    bool flowAbortOnTick = false;
    bool flowAbortOnRelevant = false;
    BtDecoratorAbortRequest flowAbortRequest = BtDecoratorAbortRequest::ConditionResultChanged;
};

} // namespace rocks::ai_fixture
