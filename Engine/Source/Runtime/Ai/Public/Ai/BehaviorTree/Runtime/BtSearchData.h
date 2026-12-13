#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeIndex.h>
#include <Ai/BehaviorTree/Runtime/BtSearchUpdate.h>
#include <Ai/BehaviorTree/Runtime/BtSearchUpdateNotify.h>
#include <Core/Containers/Array.h>

namespace rocks {

class BehaviorTreeComponent;
class BtRuntimeNode;

// 실행기 탐색 상태다(UE FBehaviorTreeSearchData — Docs/Design/AiRuntime 4.2절). component가 하나
// 가지며 탐색·알림 콜백(composite 다음 자식, decorator 활성 알림, service 탐색 시작)에 넘긴다.
// 보조 노드 활성 갱신은 바로 적용하지 않고 pendingUpdates에 모아 탐색이 끝나면 적용한다.
//
// 사용 예(decorator 활성 알림):
//   void OnNodeActivation(BtSearchData& search) const noexcept override {
//       BtNodeMemory<CooldownMemory>::Get(search.NodeMemory(*this)).started = true;
//   }
//
// 스레드: component(World 게임 스레드) 전용이다.
struct ROCKS_AI_API BtSearchData {
    BtSearchData(BehaviorTreeComponent& owner, Allocator& allocator) noexcept
        : pendingUpdates(allocator), pendingNotifies(allocator), owner_(&owner) {
    }

    BtSearchData(const BtSearchData&) = delete;
    BtSearchData& operator=(const BtSearchData&) = delete;

    BehaviorTreeComponent& Owner() const noexcept {
        return *owner_;
    }

    // 갱신을 넣는다(UE AddUniqueUpdate): 같은 노드의 앞 항목을 지우고, 같은 모드면 더하지 않고,
    // 짝(Add 뒤 Remove, Remove 뒤 Add)이면 둘 다 없앤다. 활성이 아닌 보조 노드의 Remove는 더하지
    // 않는다. service의 Add는 postUpdate다. 미리 잡은 용량을 넘으면 Error 로그 뒤 버린다(4.11절).
    void AddUniqueUpdate(const BtSearchUpdate& update) noexcept;

    // 새 탐색 번호를 준다(UE AssignSearchId — component마다 1부터).
    void AssignSearchId() noexcept {
        searchId = nextSearchId_++;
    }

    // 상태를 비운다(UE Reset — 탐색 번호 카운터는 그대로다).
    void Reset() noexcept;

    // 활성 instance에서 node의 instance memory·special memory다(UE GetNodeMemory<T>(SearchData)).
    uint8* NodeMemory(const BtRuntimeNode& node) const noexcept;
    uint8* SpecialMemory(const BtRuntimeNode& node) const noexcept;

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
    BehaviorTreeComponent* owner_;
    int32 nextSearchId_ = 1;
};

} // namespace rocks
