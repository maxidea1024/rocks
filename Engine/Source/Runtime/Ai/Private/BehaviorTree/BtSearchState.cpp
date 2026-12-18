#include <Ai/BehaviorTree/Runtime/BtSearchState.h>

// 실행기 탐색 상태의 값 부분이다(UE FBehaviorTreeSearchData — Docs/Design/AiRuntime 4.2절).
namespace rocks {

void BtSearchState::Reset() noexcept {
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

} // namespace rocks
