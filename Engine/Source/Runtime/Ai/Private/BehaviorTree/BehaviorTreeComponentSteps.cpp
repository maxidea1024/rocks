#include "../AiLog.h"
#include "Debugger/BehaviorTreeStepWriter.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeDebugSubsystem.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeNodeValue.h>
#include <Ai/BehaviorTree/Debugger/BehaviorTreeStepsEnabled.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeNode.h>
#include <Core/Move.h>
#include <World/World.h>

// behavior tree의 실행 단계를 모으고 내는 자리다(Docs/Design/AiRuntime 17.2절). 거친 노드는
// 탐색 코드가 stepWriter_에 적는다.
namespace rocks {

void BehaviorTreeComponent::UpdateStepWriter() noexcept {
    const BehaviorTreeDebugSubsystem* const debug =
        BehaviorTreeStepsEnabled && HasWorld()
            ? GetWorld().GetSubsystem<BehaviorTreeDebugSubsystem>()
            : nullptr;
    if (debug == nullptr || !debug->HasObservers()) {
        stepWriter_.Reset();
        return;
    }

    if (stepWriter_) {
        return;
    }

    auto made = UniquePtr<detail::BehaviorTreeStepWriter>::TryMake(*allocator_, *allocator_);
    if (!made) {
        // 다음 Tick에 다시 한다. 알리는 것은 한 번이다.
        if (!hasReportedStepWriter_) {
            hasReportedStepWriter_ = true;
            Log::Warning(LogBehaviorTree, "Behavior tree ({Asset}) can't record its steps: {Error}",
                         CurrentAssetName(), ErrorCodeName(made.Error()));
        }

        return;
    }

    hasReportedStepWriter_ = false;
    stepWriter_ = Move(made.Value());
}

void BehaviorTreeComponent::BeginStep(bool hasActiveNodes) noexcept {
    if (stepWriter_) {
        stepWriter_->Begin(*this, ++stepNumber_, stepRun_, hasActiveNodes);
    }
}

Result<void>
BehaviorTreeComponent::DescribeNodeValues(usize instanceIndex,
                                          Array<BehaviorTreeNodeValue>& out) const noexcept {
    const BtInstance* const instance = Instance(instanceIndex);
    const usize count = instance != nullptr ? instance->tree->NodeCount() : 0;
    for (usize index = 0; index < count; ++index) {
        const BtRuntimeNode& node = *instance->tree->Node(index);
        BehaviorTreeNodeValue value(*allocator_);
        value.node = node.ExecutionIndex();
        if (auto described =
                node.DescribeRuntimeValues(*this, instance->NodeMemory(node), value.text);
            !described) {
            return described;
        }

        if (value.text.IsEmpty()) {
            continue;
        }

        if (auto added = out.TryPushBack(Move(value)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
