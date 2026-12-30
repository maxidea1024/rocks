#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <Core/Move.h>

namespace rocks {

// node memory 형식 T의 도우미다(UE InitializeNodeMemory<T>·CastInstanceNodeMemory — Docs/Design/
// AiRuntime 3.5절·4.7절). 실행 노드의 memory 함수(크기·정렬·생성)가 쓴다. memory는 template이
// 정렬을 지켜 준 블록이다.
//
// T는 trivially copyable이어야 한다(AID16): 실행기가 탐색 되돌림과 하위 트리 저장에서 블록을 byte로
// 복사한다. 문자열·배열처럼 할당한 자원은 node memory에 두지 않는다.
//
// 사용 예:
//   struct WaitMemory { float remaining = 0.0f; };
//   usize InstanceMemorySize() const noexcept override { return BtNodeMemory<WaitMemory>::Size; }
//   void InitializeMemory(BehaviorTreeComponent&, uint8* memory,
//                         BtMemoryInit reason) const noexcept override {
//       BtNodeMemory<WaitMemory>::Initialize(memory, reason);
//   }
//   BtNodeMemory<WaitMemory>::Get(memory).remaining = waitTime;
template <class T>
struct BtNodeMemory {
    static_assert(IsTriviallyCopyableV<T>,
                  "Behavior tree node memory must be trivially copyable (AiRuntime AID16)");

    static constexpr usize Size = sizeof(T);
    static constexpr usize Alignment = alignof(T);

    // Initialize면 기본값으로 만든다. RestoreSubtree는 보관한 byte를 그대로 쓴다(UE
    // InitializeNodeMemory<T>).
    static T& Initialize(uint8* memory, BtMemoryInit reason) noexcept {
        if (reason == BtMemoryInit::Initialize) {
            InitializeAt<T>(memory);
        }

        return Get(memory);
    }

    static T& Get(uint8* memory) noexcept {
        return *static_cast<T*>(static_cast<void*>(memory));
    }

    static const T& Get(const uint8* memory) noexcept {
        return *static_cast<const T*>(static_cast<const void*>(memory));
    }
};

} // namespace rocks
