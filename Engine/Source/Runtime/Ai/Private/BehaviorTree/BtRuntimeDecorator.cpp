#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeComposite.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeDecorator.h>

// decorator 실행 기반의 흐름 중단 요청이다(UE UBTDecorator::ConditionalFlowAbort —
// Docs/Design/AiRuntime 5.3절).
namespace rocks {

void BtRuntimeDecorator::ConditionalFlowAbort(BehaviorTreeComponent& owner,
                                              BtDecoratorAbortRequest request) const noexcept {
    if (flowAbortMode_ == BtFlowAbortMode::None) {
        return;
    }

    // 뿌리 decorator(부모 없음)와 stack 밖 가지는 요청할 곳이 없다(UE).
    const BtRuntimeComposite* parent = ParentNode();
    if (parent == nullptr) {
        return;
    }

    const int32 instanceIndex = owner.FindInstanceContainingNode(*parent);
    if (instanceIndex < 0) {
        return;
    }

    uint8* memory = owner.NodeMemory(*this, instanceIndex);
    if (!WrappedCanExecute(owner, memory)) {
        owner.RequestBranchDeactivation(*this);
    } else {
        owner.RequestBranchActivation(*this, request == BtDecoratorAbortRequest::ConditionPassing);
    }
}

} // namespace rocks
