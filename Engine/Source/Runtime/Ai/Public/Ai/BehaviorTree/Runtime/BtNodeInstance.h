#pragma once

#include <Base/Types.h>

namespace rocks {

// node memory가 쥐는 실행 객체 번호다. 0은 없음이고, 한 component에서 다시 쓰지 않는다.
using BtNodeInstanceKey = uint32;
inline constexpr BtNodeInstanceKey InvalidBtNodeInstanceKey = 0;

// 노드가 트리 instance마다 하나씩 가지는 실행 객체의 기반이다(UE bCreateNodeInstance로 만드는 노드
// 객체 — Docs/Design/AiRuntime 4.7절, AID101). node memory는 byte로 복사되므로 할당한 자원을 둘 수
// 없다. 그런 것이 필요한 노드는 이것을 파생해 BehaviorTreeComponent::AddNodeInstance에 맡기고
// memory에는 번호만 둔다.
//
// 사용 예:
//   void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
//                         BtMemoryInit reason) const noexcept override {
//       auto& state = BtNodeMemory<MyMemory>::Initialize(memory, reason);
//       if (reason == BtMemoryInit::Initialize) {
//           auto made = SharedPtr<MyInstance>::TryMake(allocator_);
//           auto added = made ? owner.AddNodeInstance(made.Value())
//                             : Result<BtNodeInstanceKey>::Failure(made.Error());
//           // 실패하면 0을 두고, ExecuteTask가 null을 보고 Failed를 돌려준다.
//           state.instance = added ? added.Value() : InvalidBtNodeInstanceKey;
//       }
//   }
//   void CleanupMemory(BehaviorTreeComponent& owner, uint8* memory,
//                      BtMemoryClear reason) const noexcept override {
//       if (reason == BtMemoryClear::Destroy) {
//           static_cast<void>(
//               owner.RemoveNodeInstance(BtNodeMemory<MyMemory>::Get(memory).instance));
//       }
//   }
class BtNodeInstance {
public:
    BtNodeInstance() noexcept = default;
    BtNodeInstance(const BtNodeInstance&) = delete;
    BtNodeInstance& operator=(const BtNodeInstance&) = delete;
    virtual ~BtNodeInstance() noexcept = default;
};

} // namespace rocks
