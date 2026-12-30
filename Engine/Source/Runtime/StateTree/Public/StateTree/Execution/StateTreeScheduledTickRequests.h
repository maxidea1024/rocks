#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <StateTree/Execution/StateTreeScheduledTick.h>
#include <StateTree/Execution/StateTreeScheduledTickHandle.h>

namespace rocks {

// 한 실행의 일정 tick 요청 목록이다(UE FStateTreeExecutionState::ScheduledTickRequests —
// Docs/Design/StateTree 9.13절). StateTreeInstanceData가 가진다. 노드는 실행 문맥의
// AddScheduledTickRequest·UpdateScheduledTickRequest·RemoveScheduledTickRequest를 쓴다.
class ROCKS_STATETREE_API StateTreeScheduledTickRequests {
public:
    explicit StateTreeScheduledTickRequests(Allocator& allocator) noexcept : requests_(allocator) {
    }

    // 요청을 더한다. 까닭이 None이면 ScheduledTickRequest로 채운다(Update도 같다). 실패는
    // OutOfMemory뿐이다.
    Result<StateTreeScheduledTickHandle> Add(StateTreeScheduledTick tick) noexcept;

    // 요청을 바꾸거나 지운다. handle의 요청이 없으면 거짓이다.
    bool Update(StateTreeScheduledTickHandle handle, StateTreeScheduledTick tick) noexcept;
    bool Remove(StateTreeScheduledTickHandle handle) noexcept;

    // 요청을 모두 지운다. 번호는 이어 간다(앞 실행의 handle이 새 요청을 가리키지 않는다).
    void Clear() noexcept;

    // 요청을 하나로 모은 값이다: EveryFrame, NextFrame, 가장 짧은 After, Sleep 순이다. 요청이
    // 없으면 Sleep이다.
    StateTreeScheduledTick Best() const noexcept {
        return best_;
    }

private:
    struct Request {
        StateTreeScheduledTickHandle handle;
        StateTreeScheduledTick tick;
    };

    static StateTreeScheduledTick WithRequestReason(const StateTreeScheduledTick& tick) noexcept;
    // 없으면 Size()다.
    usize Find(StateTreeScheduledTickHandle handle) const noexcept;
    void UpdateBest() noexcept;

    Array<Request> requests_;
    StateTreeScheduledTick best_;
    uint32 lastHandle_ = 0;
};

} // namespace rocks
