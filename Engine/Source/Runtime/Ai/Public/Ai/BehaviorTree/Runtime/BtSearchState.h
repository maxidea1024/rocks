#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeIndex.h>
#include <Ai/BehaviorTree/Runtime/BtSearchUpdate.h>
#include <Ai/BehaviorTree/Runtime/BtSearchUpdateNotify.h>
#include <Core/Containers/Array.h>

namespace rocks {

// 실행기 탐색 상태의 값 부분이다(UE FBehaviorTreeSearchData에서 OwnerComp를 뺀 것 — Docs/Design/
// AiRuntime 4.2절). component가 ROCKS_NATIVE 멤버로 담고, 콜백에는 owner를 함께 묶은 stack view
// BtSearchData로 넘긴다. owner를 여기 두지 않는 까닭은 ROCKS_NATIVE 멤버가 Object 날 포인터를 담지
// 못해서다(RMC2205).
//
// 사용 예(composite 다음 자식):
//   if (memory.lastSearchId == search.state.searchId) { search.state.postponeSearch = true; }
//
// 스레드: component(World 게임 스레드) 전용이다.
struct ROCKS_AI_API BtSearchState {
    explicit BtSearchState(Allocator& allocator) noexcept
        : pendingUpdates(allocator), pendingNotifies(allocator) {
    }

    BtSearchState(const BtSearchState&) = delete;
    BtSearchState& operator=(const BtSearchState&) = delete;

    // 새 탐색 번호를 준다(UE AssignSearchId — component마다 1부터).
    void AssignSearchId() noexcept {
        searchId = nextSearchId_++;
    }

    // 상태를 비운다(UE Reset — 탐색 번호 카운터는 그대로다).
    void Reset() noexcept;

    // 탐색 중 보조 노드·병렬 task 활성 갱신이다.
    Array<BtSearchUpdate> pendingUpdates;
    // 탐색이 끝나면 보낼 instance 알림이다.
    Array<BtSearchUpdateNotify> pendingNotifies;
    // 탐색을 시작한 composite다.
    BtNodeIndex searchRootNode;
    // 탐색이 들어갈 수 있는 처음·끝 위치다(다시 시작 요청의 범위).
    BtNodeIndex searchStart;
    BtNodeIndex searchEnd;
    int32 searchId = 0;
    // 되돌릴 활성 instance 번호다(없으면 -1).
    int32 rollbackInstanceIndex = -1;
    // 비활성으로 만든 가지 범위와 그 되돌림 사본이다.
    BtNodeIndex deactivatedBranchStart;
    BtNodeIndex deactivatedBranchEnd;
    BtNodeIndex rollbackDeactivatedBranchStart;
    BtNodeIndex rollbackDeactivatedBranchEnd;
    // 비활성 가지 안 노드의 실행 요청을 버린다.
    bool filterOutRequestFromDeactivatedBranch = false;
    // 지금 탐색을 다음 Tick으로 미룬다.
    bool postponeSearch = false;
    // task 탐색 중이다.
    bool searchInProgress = false;
    // 되돌릴 때 활성 노드 memory는 지금 값을 지킨다.
    bool preserveActiveNodeMemoryOnRollback = false;

private:
    int32 nextSearchId_ = 1;
};

} // namespace rocks
