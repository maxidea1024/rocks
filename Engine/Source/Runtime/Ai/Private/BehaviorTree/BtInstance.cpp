#include <Ai/BehaviorTree/Runtime/BtInstance.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeAuxiliary.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Runtime/BtSearchData.h>
#include <Core/Assert.h>

// 실행 instance다(UE FBehaviorTreeInstance — Docs/Design/AiRuntime 4.2절).
namespace rocks {

bool BtInstance::HasActiveNode(BtExecutionIndex executionIndex) const noexcept {
    if (activeNode != nullptr && activeNode->ExecutionIndex() == executionIndex) {
        return activeNodeType == BtActiveNode::ActiveTask;
    }

    for (const BtParallelTask& task : parallelTasks) {
        if (task.taskNode != nullptr && task.taskNode->ExecutionIndex() == executionIndex) {
            return task.status == BtTaskStatus::Active;
        }
    }

    for (const BtRuntimeAuxiliary* node : activeAuxNodes) {
        if (node->ExecutionIndex() == executionIndex) {
            return true;
        }
    }

    return false;
}

void BtInstance::DeactivateNodes(BtSearchData& search, uint16 instanceIndex) const noexcept {
    for (usize index = search.state.pendingUpdates.Size(); index > 0; --index) {
        const BtSearchUpdate& update = search.state.pendingUpdates[index - 1];
        if (update.instanceIndex == instanceIndex && update.mode == BtNodeUpdateMode::Add) {
            (void)search.state.pendingUpdates.TryRemoveAt(index - 1, 1);
        }
    }

    for (const BtRuntimeAuxiliary* node : activeAuxNodes) {
        BtSearchUpdate update;
        update.auxNode = node;
        update.instanceIndex = instanceIndex;
        update.mode = BtNodeUpdateMode::Remove;
        search.AddUniqueUpdate(update);
    }
}

bool BtInstance::IsAuxNodeActive(const BtRuntimeAuxiliary& node) const noexcept {
    for (const BtRuntimeAuxiliary* active : activeAuxNodes) {
        if (active == &node) {
            return true;
        }
    }

    return false;
}

void BtInstance::AddToActiveAuxNodes(const BtRuntimeAuxiliary& node) noexcept {
    ROCKS_ASSERT(!iteratingAuxNodes);
    // 용량은 push 때 template 보조 노드 수만큼 잡았다(4.11절 — 노드마다 한 번만 들어온다).
    ROCKS_ASSERT(activeAuxNodes.Size() < activeAuxNodes.Capacity());
    (void)activeAuxNodes.TryPushBack(&node);
}

void BtInstance::RemoveFromActiveAuxNodes(const BtRuntimeAuxiliary& node) noexcept {
    ROCKS_ASSERT(!iteratingAuxNodes);
    for (usize index = 0; index < activeAuxNodes.Size(); ++index) {
        if (activeAuxNodes[index] == &node) {
            (void)activeAuxNodes.TryRemoveAtSwap(index);
            return;
        }
    }
}

bool BtInstance::AddToParallelTasks(const BtRuntimeTask& task, BtTaskStatus status) noexcept {
    ROCKS_ASSERT(iteratingParallelTask < 0);
    // 용량은 push 때 병렬 칸마다 2를 잡았다(5.5절). 넘으면 계약 위반이다.
    if (parallelTasks.Size() >= parallelTasks.Capacity()) {
        return false;
    }

    (void)parallelTasks.TryPushBack(BtParallelTask{&task, status});
    return true;
}

void BtInstance::RemoveParallelTaskAt(usize index) noexcept {
    ROCKS_ASSERT(index < parallelTasks.Size());
    ROCKS_ASSERT(iteratingParallelTask < 0 || static_cast<usize>(iteratingParallelTask) == index);
    (void)parallelTasks.TryRemoveAt(index, 1);
}

void BtInstance::MarkParallelTaskAsAbortingAt(usize index) noexcept {
    ROCKS_ASSERT(index < parallelTasks.Size());
    parallelTasks[index].status = BtTaskStatus::Aborting;
}

uint8* BtInstance::NodeMemory(const BtRuntimeNode& node) const noexcept {
    return instanceMemory.Data() == nullptr ? nullptr : instanceMemory.Data() + node.MemoryOffset();
}

uint8* BtInstance::SpecialMemory(const BtRuntimeNode& node) const noexcept {
    return instanceMemory.Data() == nullptr ? nullptr
                                            : instanceMemory.Data() + node.SpecialMemoryOffset();
}

} // namespace rocks
