#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <StateTree/Execution/StateTreeActiveListener.h>

namespace rocks {

// 한 실행에 묶인 콜백 목록이다(UE FStateTreeDelegateActiveListeners — Docs/Design/StateTree
// 9.12절). StateTreeInstanceData가 가지고 실행기가 쓴다. 노드는 StateTreeExecutionContext의
// BindDelegate·UnbindDelegate·BroadcastDelegate를 쓴다.
//
// 항목은 하나씩 할당한다. 콜백 안에서 새로 묶어 목록이 늘어도 실행 중인 콜백의 주소가 바뀌지
// 않는다. 알리는 동안(BroadcastScope) 뺀 항목은 마커만 달아 두고 가장 바깥 알리기가 끝날 때 지운다.
class ROCKS_STATETREE_API StateTreeActiveListeners {
public:
    // 알리는 동안이다. 겹칠 수 있다.
    class ROCKS_STATETREE_API BroadcastScope {
    public:
        explicit BroadcastScope(StateTreeActiveListeners& listeners) noexcept;
        ~BroadcastScope() noexcept;
        BroadcastScope(const BroadcastScope&) = delete;
        BroadcastScope& operator=(const BroadcastScope&) = delete;

    private:
        StateTreeActiveListeners& listeners_;
    };

    explicit StateTreeActiveListeners(Allocator& allocator) noexcept
        : allocator_(allocator), entries_(allocator) {
    }

    ~StateTreeActiveListeners() noexcept;
    StateTreeActiveListeners(const StateTreeActiveListeners&) = delete;
    StateTreeActiveListeners& operator=(const StateTreeActiveListeners&) = delete;

    // 항목 수와 묶은 순서의 항목이다(알리는 동안에는 뺀 항목도 센다).
    usize Size() const noexcept {
        return entries_.Size();
    }

    StateTreeActiveListener& At(usize index) noexcept {
        return *entries_[index];
    }

    // 끝에 더하고 같은 tree의 같은 listener가 묶은 앞 항목을 뺀다. 할당 실패면 앞 항목은 그대로다.
    Result<void> TryAdd(StateTreeActiveListener listener) noexcept;

    // 실행 tree tree의 listener가 묶은 항목을 뺀다(없으면 아무 일도 없다).
    void Remove(uint32 tree, const StateTreeDelegateListener& listener) noexcept;

    // 활성에서 빠진 상태의 항목을 지운다. 알리는 동안 부르면 Fatal이다.
    void RemoveState(uint32 stateId) noexcept;

    // 없어지는 실행 tree의 항목을 뺀다. 알리는 동안에도 부를 수 있다(전환 task의 콜백 안에서 고르다
    // 만 tree).
    void RemoveTree(uint32 tree) noexcept;

    // 모두 지운다. 알리는 동안 부르면 Fatal이다.
    void Clear() noexcept;

private:
    // tree의 listener가 묶은 살아 있는 항목 번호다([0, count) — 없으면 count).
    usize Find(uint32 tree, StateTreeIndex16 listener, usize count) const noexcept;
    void RemoveAt(usize index) noexcept;
    void CheckNotBroadcasting() const noexcept;

    Allocator& allocator_;
    Array<UniquePtr<StateTreeActiveListener>> entries_;
    uint32 broadcasting_ = 0;
    bool hasRemoved_ = false;
};

} // namespace rocks
