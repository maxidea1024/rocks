#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeAuxiliary.h>

namespace rocks {

struct BtSearchData;

// decorator 실행 기반이다(UE UBTDecorator의 동작 몫 — Docs/Design/AiRuntime 3.5절). 반전·중단
// 모드·주입 표지는 template 만들기가 채운다. 기본 조건은 참이다(UE). 부르는 쪽은 AI2b·AI2c다.
class ROCKS_AI_API BtRuntimeDecorator : public BtRuntimeAuxiliary {
public:
    // 조건 결과를 뒤집는지다(UE IsInversed).
    bool InverseCondition() const noexcept {
        return inverseCondition_;
    }

    // 부모 composite에 맞게 고친 중단 모드다(UE GetFlowAbortMode — 3.7절 4).
    BtFlowAbortMode FlowAbortMode() const noexcept {
        return flowAbortMode_;
    }

    // 하위 트리 root decorator를 이 가지에 주입한 것인지다(UE IsInjected — 3.7절 6).
    bool IsInjected() const noexcept {
        return injected_;
    }

    // 실행기 알림 표지다(UE bNotifyActivation·bNotifyDeactivation·bNotifyProcessed — 파생이
    // 생성자에서 정한다).
    bool NotifyActivation() const noexcept {
        return notifyActivation_;
    }

    bool NotifyDeactivation() const noexcept {
        return notifyDeactivation_;
    }

    bool NotifyProcessed() const noexcept {
        return notifyProcessed_;
    }

    // --- 실행기 도우미(UE Wrapped* — Docs/Design/AiRuntime 4.5절) ---

    // 반전을 적용한 조건이다(UE WrappedCanExecute).
    bool WrappedCanExecute(BehaviorTreeComponent& owner, uint8* memory) const noexcept {
        return inverseCondition_ != CalculateRawConditionValue(owner, memory);
    }

    // 표지가 켜졌으면 알림을 부른다(UE WrappedOnNodeActivation 등).
    void WrappedOnNodeActivation(BtSearchData& search) const noexcept {
        if (notifyActivation_) {
            OnNodeActivation(search);
        }
    }

    void WrappedOnNodeDeactivation(BtSearchData& search, BtNodeResult result) const noexcept {
        if (notifyDeactivation_) {
            OnNodeDeactivation(search, result);
        }
    }

    void WrappedOnNodeProcessed(BtSearchData& search, BtNodeResult& result) const noexcept {
        if (notifyProcessed_) {
            OnNodeProcessed(search, result);
        }
    }

    // 조건이 바뀌었을 때 실행 흐름 변경을 요청한다(UE ConditionalFlowAbort — Docs/Design/
    // AiRuntime 5.3절). 관찰 decorator(blackboard key 관찰·Tick 검사)가 부른다. 중단 모드가
    // None이거나 부모 composite가 instance stack에 없으면 할 일이 없다. 조건(반전 적용)이 통과하지
    // 않으면 RequestBranchDeactivation, 통과하면 RequestBranchActivation(request ==
    // ConditionPassing)이다.
    //
    // 사용 예(Tick에서 조건을 다시 보는 decorator):
    //   void TickNode(BehaviorTreeComponent& owner, uint8* memory, float) const noexcept override {
    //       ConditionalFlowAbort(owner, BtDecoratorAbortRequest::ConditionResultChanged);
    //   }
    void ConditionalFlowAbort(BehaviorTreeComponent& owner,
                              BtDecoratorAbortRequest request) const noexcept;

    // 반전 전 조건 값이다(UE CalculateRawConditionValue).
    virtual bool CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                            uint8* memory) const noexcept {
        (void)owner;
        (void)memory;
        return true;
    }

    // 가지 노드가 활성·비활성·처리될 때다(UE OnNodeActivation·OnNodeDeactivation·
    // OnNodeProcessed — search 형식은 AI2b가 정한다).
    virtual void OnNodeActivation(BtSearchData& search) const noexcept {
        (void)search;
    }

    virtual void OnNodeDeactivation(BtSearchData& search, BtNodeResult result) const noexcept {
        (void)search;
        (void)result;
    }

    virtual void OnNodeProcessed(BtSearchData& search, BtNodeResult& result) const noexcept {
        (void)search;
        (void)result;
    }

protected:
    BtRuntimeDecorator() noexcept : BtRuntimeAuxiliary(BtRuntimeNodeKind::Decorator) {
    }

    bool notifyActivation_ = false;
    bool notifyDeactivation_ = false;
    bool notifyProcessed_ = false;

private:
    friend class BehaviorTreeTemplateBuilder;

    BtFlowAbortMode flowAbortMode_ = BtFlowAbortMode::None;
    bool inverseCondition_ = false;
    bool injected_ = false;
};

} // namespace rocks
