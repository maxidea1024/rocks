#pragma once

#include "../Script/BtScriptBinding.h"

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Base/Types.h>
#include <Core/Text/String.h>

namespace rocks {

// BtScriptDecorator 재정의 가능 함수 번호다(Docs/Design/AiRuntime 14.5절). 일반 버전 바로 뒤가 AI
// 버전이다.
enum class BtScriptDecoratorFunction : uint8 {
    Condition,
    ConditionAi,
    ExecutionStart,
    ExecutionStartAi,
    ExecutionFinish,
    ExecutionFinishAi,
    ObserverActivated,
    ObserverActivatedAi,
    ObserverDeactivated,
    ObserverDeactivatedAi,
    Tick,
    TickAi,
    Count
};

// BtDecoratorScriptNode 실행 노드다(UE UBTDecorator_BlueprintBase의 동작 몫 — 14.7절). 공유 노드라
// 쓰는 알림 표지를 모두 켜고 처리기가 호출 때의 구현 판정으로 거른다(AID86).
class BtRuntimeScriptDecorator final : public BtRuntimeDecorator {
public:
    // checkOnlyChanges는 에셋 노드의 checkConditionOnlyBlackboardChanges다.
    BtRuntimeScriptDecorator(BtScriptBinding binding, String description,
                             bool checkOnlyChanges) noexcept;

    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<BtScriptNodeMemory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<BtScriptNodeMemory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;
    void CleanupMemory(BehaviorTreeComponent& owner, uint8* memory,
                       BtMemoryClear reason) const noexcept override;

    // 조건 구현의 결과다. 구현 없음·부르지 못함·실패는 거짓이다.
    bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                    uint8* memory) const noexcept override;
    void OnNodeActivation(BtSearchData& search) const noexcept override;
    void OnNodeDeactivation(BtSearchData& search, BtNodeResult result) const noexcept override;
    void OnBecomeRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    void OnCeaseRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    // ReceiveTick 뒤 조건을 (관찰하는 key가 바뀔 때만 보는 설정이 아니면) 다시 보고 중단 모드대로
    // 가지 활성·비활성을 요청한다.
    void TickNode(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;

private:
    // 관찰하던 가지를 어떻게 할지다(UE EAbortType).
    enum class BranchRequest : uint8 {
        None,
        Leave,
        Enter
    };

    // 조건을 다시 보고 중단 모드에 맞는 요청을 정한다(UE EvaluateAbortType).
    BranchRequest JudgeBranch(BehaviorTreeComponent& owner, BtScriptNode& script,
                              BtScriptPick condition) const noexcept;
    void RequestBranch(BehaviorTreeComponent& owner, BranchRequest request) const noexcept;
    // script의 key 필드가 가리키는 key를 관찰한다(중단 모드가 있을 때 — UE OnBecomeRelevant).
    void ObserveKeys(BehaviorTreeComponent& owner, BtScriptNode& script,
                     ObjectHandle object) const noexcept;
    // 관찰하던 key가 바뀌었다. 노드 객체가 없으면 관찰을 푼다.
    BlackboardNotificationResult OnObservedKeyChanged(const BlackboardComponent& blackboard,
                                                      ObjectHandle object) const noexcept;
    // 조건을 부른다(pick은 이 script의 Condition 판정이다).
    bool EvaluateCondition(BtScriptNode& script, BtScriptPick pick) const noexcept;

    BtScriptBinding binding_;
    String description_;
    bool checkOnlyChanges_ = false;
};

} // namespace rocks
