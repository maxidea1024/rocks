#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <StateTree/Execution/StateTreeActiveFrame.h>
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

// 활성 상태 경로다(UE FStateTreeActiveStates — Docs/Design/StateTree 4.2·10.9절). 뿌리부터 모든
// frame의 상태를 이어 놓는다. 연결 상태 바로 뒤에 그것이 부른 Subtree의 상태가 온다. 상태는
// StateTreeMaxActivePathStates개, frame은 StateTreeMaxActiveFrames개까지다.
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

    // 실행 tree tree에 있는 state의 번호다(뒤에서부터 찾는다. 없거나 무효 handle이면 Num()).
    // handle은 tree마다의 번호라 tree로 가린다.
    uint32 IndexOf(StateTreeStateHandle state, uint32 tree) const noexcept;

    // 위 상태의 id다(없으면 0 — UE FindStateID).
    uint32 IdOf(StateTreeStateHandle state, uint32 tree) const noexcept;

    // 마지막 frame 뒤에 더한다. frame이 없으면 Fatal이다. 경로나 frame이 가득이면 거짓이고 바뀌지
    // 않는다.
    bool Push(StateTreeActiveState state) noexcept;

    // 마지막을 뺀다(비어 있으면 Fatal). frame의 첫 상태였으면 그 frame도 뺀다.
    void Pop() noexcept;

    // 이 뒤에 더하는 상태가 들 frame을 연다. tree는 실행 tree의 id다. 가득이면 거짓이다.
    bool PushFrame(StateTreeStateHandle rootState, uint32 tree) noexcept;

    // 앞 stateCount개 상태와 앞 frameCount개 frame만 남긴다. 지금보다 크거나 남는 frame이
    // stateCount 뒤에서 시작하면 Fatal이다.
    void Truncate(uint32 stateCount, uint32 frameCount) noexcept;

    // 앞 frameCount개 frame과 그 상태들만 남긴다(지금보다 크면 Fatal).
    void KeepFrames(uint32 frameCount) noexcept;

    // 뿌리부터의 frame이다(다음 변경 전까지 유효).
    Span<const StateTreeActiveFrame> Frames() const noexcept {
        return Span<const StateTreeActiveFrame>(frames_, frameCount_);
    }

    // index번 상태가 든 frame의 번호다(index가 Num() 이상이면 Fatal).
    uint32 FrameOf(uint32 index) const noexcept;

    // index번 상태가 든 실행 tree의 id다(index가 Num() 이상이면 Fatal).
    uint32 TreeOf(uint32 index) const noexcept {
        return frames_[FrameOf(index)].tree;
    }

    // frame번 frame이 자기 실행 tree의 첫 frame인지다(범위 밖이면 Fatal). 앞 frame의 상태가 부른
    // Subtree의 frame은 아니다.
    bool IsTreeRoot(uint32 frame) const noexcept;

    // index번 상태가 자기 실행 tree의 첫 상태인지다(index가 Num() 이상이면 Fatal). 그 tree의 전역
    // 노드는 이 상태보다 먼저 돈다.
    bool BeginsTree(uint32 index) const noexcept;

    // 실행 tree tree의 첫 frame 번호다(없으면 frame 수).
    uint32 FirstFrameOf(uint32 tree) const noexcept;

    bool HasTree(uint32 tree) const noexcept {
        return FirstFrameOf(tree) != frameCount_;
    }

    void Reset() noexcept {
        num_ = 0;
        frameCount_ = 0;
    }

    // 뿌리부터의 상태들이다(다음 변경 전까지 유효).
    Span<const StateTreeActiveState> View() const noexcept {
        return Span<const StateTreeActiveState>(states_, num_);
    }

private:
    StateTreeActiveState states_[StateTreeMaxActivePathStates]{};
    StateTreeActiveFrame frames_[StateTreeMaxActiveFrames]{};
    uint32 num_ = 0;
    uint32 frameCount_ = 0;
};

} // namespace rocks
