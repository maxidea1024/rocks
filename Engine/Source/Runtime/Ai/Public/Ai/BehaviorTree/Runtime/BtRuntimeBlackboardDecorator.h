#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>
#include <Ai/Blackboard/BlackboardTypes.h>

namespace rocks {

class BlackboardComponent;

// blackboard key를 관찰하는 decorator 실행 기반이다(UE UBTDecorator_BlackboardBase의 동작 몫 —
// Docs/Design/AiRuntime 8.3절). 가지가 활성되면 key(둘째 key가 있으면 그것도)에 관찰자를 걸고
// 비활성되면 푼다. key가 바뀌면 OnBlackboardKeyValueChange를 부른다.
//
// 사용 예(key 값이 바뀌면 조건을 다시 보는 decorator):
//   class MyCheckRuntime final : public BtRuntimeBlackboardDecorator {
//   public:
//       explicit MyCheckRuntime(BlackboardKey key) noexcept : BtRuntimeBlackboardDecorator(key) {
//       }
//       bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
//                                       uint8* memory) const noexcept override;
//   };
//
// 스레드: World의 게임 스레드 전용이다.
class ROCKS_AI_API BtRuntimeBlackboardDecorator : public BtRuntimeDecorator {
public:
    // 관찰하는 key다(무효면 관찰하지 않는다).
    BlackboardKey ObservedKey() const noexcept {
        return key_;
    }

    BlackboardKey SecondObservedKey() const noexcept {
        return secondKey_;
    }

    // 관찰자를 건다(UE OnBecomeRelevant). 등록 실패는 Error 로그다.
    void OnBecomeRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;

    // 이 노드의 관찰자를 모두 푼다(UE OnCeaseRelevant — UnregisterObserversFrom(this)).
    void OnCeaseRelevant(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;

    // 관찰 key가 바뀌었다(UE OnBlackboardKeyValueChange). 기본은 바뀐 key가 관찰 key면
    // RequestBranchEvaluation(UE RequestExecution(this))이고 계속 관찰한다.
    virtual BlackboardNotificationResult
    OnBlackboardKeyValueChange(BehaviorTreeComponent& owner, BlackboardKey changed) const noexcept;

protected:
    explicit BtRuntimeBlackboardDecorator(BlackboardKey key,
                                          BlackboardKey secondKey = InvalidBlackboardKey) noexcept;

    // blackboard 통지를 받아 brain(BehaviorTreeComponent)을 빌려 OnBlackboardKeyValueChange를
    // 부른다. brain이 없거나 behavior tree가 아니면 관찰을 그만둔다(UE).
    BlackboardNotificationResult HandleBlackboardChange(const BlackboardComponent& blackboard,
                                                        BlackboardKey changed) const noexcept;

    BlackboardKey key_ = InvalidBlackboardKey;
    BlackboardKey secondKey_ = InvalidBlackboardKey;
};

} // namespace rocks
