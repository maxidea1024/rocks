#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <StateTree/Execution/StateTreeSharedEvent.h>

namespace rocks {

// 대기열이 담는 event 수 상한이다(UE FStateTreeEventQueue::MaxActiveEvents — SRD8).
inline constexpr uint32 StateTreeMaxQueuedEvents = 64;

// 처리를 기다리는 event들이다(UE FStateTreeEventQueue — Docs/Design/StateTree 9.5절).
// StateTreeInstanceData가 가지고, 쓰는 쪽은 StateTreeExecutionContext의 SendEvent·ForEachEvent·
// ConsumeEvent를 부른다. 보낸 순서를 늘 지킨다(SRD62).
//
// 순회는 순번으로 한다. 도는 동안 넣거나 빼도 안전하고, 시작한 뒤에 넣은 event는 보지 않는다:
//   uint64 sequence = 0;
//   const uint64 last = queue.LastSequence();
//   while (const StateTreeSharedEvent* event = queue.Next(sequence, last)) { ... }
//
// 스레드: 가진 쪽 스레드 전용이다.
class ROCKS_STATETREE_API StateTreeEventQueue {
public:
    explicit StateTreeEventQueue(Allocator& allocator) noexcept : entries_(allocator) {
    }

    bool HasEvents() const noexcept {
        return !entries_.IsEmpty();
    }

    usize Size() const noexcept {
        return entries_.Size();
    }

    // 뒤에 넣는다. 오류(대기열은 그대로): 빈 포인터 InvalidArgument, 가득 CapacityExceeded, 할당
    // 실패는 그 오류.
    Result<void> Push(StateTreeSharedEvent event) noexcept;

    // 같은 event(주소)를 뺀다. 없으면 거짓이다.
    bool Consume(const StateTreeSharedEvent& event) noexcept;

    // 모두 뺀다. 순번은 이어 간다(돌던 순회는 끝난다).
    void Clear() noexcept {
        entries_.Clear();
    }

    // 마지막에 넣은 event의 순번이다(넣은 적이 없으면 0).
    uint64 LastSequence() const noexcept {
        return lastSequence_;
    }

    // 순번이 sequence보다 크고 last 이하인 첫 event다(없으면 nullptr). 찾으면 sequence를 그
    // 순번으로 바꾼다. 포인터는 대기열이 바뀔 때까지만 유효하다.
    const StateTreeSharedEvent* Next(uint64& sequence, uint64 last) const noexcept;

private:
    struct Entry {
        StateTreeSharedEvent event;
        uint64 sequence = 0;
    };

    // 순번 순이다.
    Array<Entry> entries_;
    uint64 lastSequence_ = 0;
};

} // namespace rocks
