#include "../AiLog.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeAuxiliary.h>
#include <Ai/BehaviorTree/Runtime/BtSearchData.h>

// 실행기 탐색 상태다(UE FBehaviorTreeSearchData — Docs/Design/AiRuntime 4.2절).
namespace rocks {

void BtSearchData::AddUniqueUpdate(const BtSearchUpdate& update) noexcept {
    bool skipAdding = false;
    for (usize index = 0; index < pendingUpdates.Size(); ++index) {
        const BtSearchUpdate& info = pendingUpdates[index];
        if (info.auxNode == update.auxNode && info.taskNode == update.taskNode) {
            // 같은 모드는 중복이다.
            if (info.mode == update.mode) {
                skipAdding = true;
                break;
            }

            // Add·Remove 짝은 둘 다 없앤다(UE — 지운 뒤 같은 자리부터 이어 본다).
            skipAdding =
                info.mode == BtNodeUpdateMode::Remove || update.mode == BtNodeUpdateMode::Remove;
            (void)pendingUpdates.TryRemoveAt(index, 1);
            --index;
        }
    }

    // 활성이 아닌 보조 노드의 Remove는 같은 탐색의 뒤 Add를 막으므로 넣지 않는다(UE).
    if (!skipAdding && update.mode == BtNodeUpdateMode::Remove && update.auxNode != nullptr) {
        skipAdding = !owner_->IsAuxNodeActive(*update.auxNode, update.instanceIndex);
    }

    if (skipAdding) {
        return;
    }

    // 용량은 push 때 노드마다 한 항목으로 잡았다(4.11절). 넘으면 계약 위반이다.
    if (pendingUpdates.Size() >= pendingUpdates.Capacity()) {
        Log::Error(LogBehaviorTree, "Behavior tree ({Asset}) search update list is full",
                   owner_->CurrentAssetName());
        return;
    }

    BtSearchUpdate added = update;
    added.postUpdate = update.mode == BtNodeUpdateMode::Add && update.auxNode != nullptr &&
                       update.auxNode->Kind() == BtRuntimeNodeKind::Service;
    (void)pendingUpdates.TryPushBack(added);
}

void BtSearchData::Reset() noexcept {
    pendingUpdates.Clear();
    pendingNotifies.Clear();
    searchRootNode = BtNodeIndex();
    searchStart = BtNodeIndex();
    searchEnd = BtNodeIndex();
    rollbackInstanceIndex = -1;
    deactivatedBranchStart = BtNodeIndex();
    deactivatedBranchEnd = BtNodeIndex();
    filterOutRequestFromDeactivatedBranch = false;
    searchInProgress = false;
    postponeSearch = false;
    preserveActiveNodeMemoryOnRollback = false;
}

uint8* BtSearchData::NodeMemory(const BtRuntimeNode& node) const noexcept {
    return owner_->NodeMemory(node, owner_->ActiveInstanceIndex());
}

uint8* BtSearchData::SpecialMemory(const BtRuntimeNode& node) const noexcept {
    uint8* memory = NodeMemory(node);
    return memory == nullptr ? nullptr : node.SpecialMemoryFrom(memory);
}

} // namespace rocks
