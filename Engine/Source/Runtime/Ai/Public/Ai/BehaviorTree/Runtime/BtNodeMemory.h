#pragma once

#include <Base/Types.h>
#include <Core/Move.h>

namespace rocks {

// node memory 형식 T의 도우미다(UE InitializeNodeMemory<T>·CleanupNodeMemory<T>·
// CastInstanceNodeMemory — Docs/Design/AiRuntime 3.5절). 실행 노드의 memory 함수(크기·정렬·
// 생성·소멸)가 쓴다. memory는 template이 정렬을 지켜 준 블록이다.
//
// 사용 예:
//   struct WaitMemory { float remaining = 0.0f; };
//   usize InstanceMemorySize() const noexcept override { return BtNodeMemory<WaitMemory>::Size; }
//   BtNodeMemory<WaitMemory>::Get(memory).remaining = waitTime;
template <class T>
struct BtNodeMemory {
    static constexpr usize Size = sizeof(T);
    static constexpr usize Alignment = alignof(T);

    static void Initialize(uint8* memory) noexcept {
        InitializeAt<T>(memory);
    }

    static void Cleanup(uint8* memory) noexcept {
        DestroyAt(&Get(memory));
    }

    static T& Get(uint8* memory) noexcept {
        return *static_cast<T*>(static_cast<void*>(memory));
    }

    static const T& Get(const uint8* memory) noexcept {
        return *static_cast<const T*>(static_cast<const void*>(memory));
    }
};

} // namespace rocks
