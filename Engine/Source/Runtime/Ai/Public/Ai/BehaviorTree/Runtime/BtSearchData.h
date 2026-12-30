#pragma once

#include <Ai/BehaviorTree/Runtime/BtSearchState.h>

namespace rocks {

class BehaviorTreeComponent;
class BtRuntimeNode;

// 탐색·알림 콜백(composite 다음 자식, decorator 활성 알림, service 탐색 시작)에 넘기는 실행기 탐색
// view다(UE FBehaviorTreeSearchData — Docs/Design/AiRuntime 4.2절). owner component와 그 값
// BtSearchState를 묶는다. stack에서만 만들고 복사하지 않는다 — component는 값만 담는다(ROCKS_NATIVE
// 멤버는 Object 참조를 담지 못한다, RMC2205). 보조 노드 활성 갱신은 바로 적용하지 않고 state의
// pendingUpdates에 모아 탐색이 끝나면 적용한다.
//
// 사용 예(decorator 활성 알림):
//   void OnNodeActivation(BtSearchData& search) const noexcept override {
//       BtNodeMemory<CooldownMemory>::Get(search.NodeMemory(*this)).started = true;
//   }
//
// 스레드: component(World 게임 스레드) 전용이다.
struct ROCKS_AI_API BtSearchData {
    BtSearchData(BehaviorTreeComponent& owner, BtSearchState& searchState) noexcept
        : state(searchState), owner_(owner) {
    }

    BtSearchData(const BtSearchData&) = delete;
    BtSearchData& operator=(const BtSearchData&) = delete;

    BehaviorTreeComponent& Owner() const noexcept {
        return owner_;
    }

    // 갱신을 넣는다(UE AddUniqueUpdate): 같은 노드의 앞 항목을 지우고, 같은 모드면 더하지 않고,
    // 짝(Add 뒤 Remove, Remove 뒤 Add)이면 둘 다 없앤다. 활성이 아닌 보조 노드의 Remove는 더하지
    // 않는다. service의 Add는 postUpdate다. 미리 잡은 용량을 넘으면 Error 로그 뒤 버린다(4.11절).
    void AddUniqueUpdate(const BtSearchUpdate& update) const noexcept;

    // 활성 instance에서 node의 instance memory·special memory다(UE GetNodeMemory<T>(SearchData)).
    uint8* NodeMemory(const BtRuntimeNode& node) const noexcept;
    uint8* SpecialMemory(const BtRuntimeNode& node) const noexcept;

    // 탐색 값이다(component가 담은 BtSearchState).
    BtSearchState& state;

private:
    BehaviorTreeComponent& owner_;
};

} // namespace rocks
