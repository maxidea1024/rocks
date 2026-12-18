#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 활성 상태 하나다(handle과 실행 id — 같은 handle을 새로 들어가면 새 id다).
struct StateTreeActiveState {
    StateTreeStateHandle state;
    // 0이 아닌 실행 순번이다(UE FActiveStateID — 0은 없음).
    uint32 id = 0;

    friend constexpr bool operator==(const StateTreeActiveState&,
                                     const StateTreeActiveState&) noexcept = default;
};

// 활성 상태 경로다(UE FStateTreeActiveStates — Docs/Design/StateTree 4.2절). 뿌리부터 최대
// StateTreeMaxActiveStates개다.
//
// 사용 예:
//   const StateTreeActiveStates& active = context.ActiveStates();
//   for (uint32 index = 0; index < active.Num(); ++index) { use(active[index].state); }
class ROCKS_STATETREE_API StateTreeActiveStates {
public:
    uint32 Num() const noexcept {
        return num_;
    }

    bool IsEmpty() const noexcept {
        return num_ == 0;
    }

    // index가 Num() 이상이면 Fatal이다.
    const StateTreeActiveState& operator[](uint32 index) const noexcept;

    // 비어 있으면 Fatal이다.
    const StateTreeActiveState& Last() const noexcept;

    bool Contains(uint32 id) const noexcept;

    // 뒤에서부터 찾은 id의 번호다(없으면 Num()).
    uint32 IndexOfReverse(uint32 id) const noexcept;

    // 뒤에서부터 찾은 같은 handle의 id다(없거나 무효 handle이면 0 — UE FindStateID).
    uint32 IdOfReverse(StateTreeStateHandle state) const noexcept;

    // 뒤에 더한다(가득이면 거짓 — 바뀌지 않는다).
    bool Push(StateTreeActiveState state) noexcept;

    // 마지막을 뺀다(비어 있으면 Fatal).
    void Pop() noexcept;

    // 앞 count개만 남긴다(count가 Num()보다 크면 Fatal).
    void Truncate(uint32 count) noexcept;

    void Reset() noexcept {
        num_ = 0;
    }

    // 뿌리부터의 상태들이다(다음 변경 전까지 유효).
    Span<const StateTreeActiveState> View() const noexcept {
        return Span<const StateTreeActiveState>(states_, num_);
    }

private:
    StateTreeActiveState states_[StateTreeMaxActiveStates]{};
    uint32 num_ = 0;
};

} // namespace rocks
