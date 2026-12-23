#pragma once

#include <Base/Types.h>
#include <Core/Move.h>
#include <StateTree/Execution/StateTreeSharedEvent.h>
#include <StateTree/StateTreeCompactEventDesc.h>

namespace rocks {

// 상태 선택과 전환이 차례로 시도할 event 후보다(UE의 event 목록 배열 — Docs/Design/StateTree
// 9.6·9.7절). 정해진 후보 하나이거나, 대기열에서 desc에 맞는 event들이다. 대기열을 순번으로
// 따라가므로 시도하는 동안 event를 보내거나 빼도 된다. StateTreeExecutionCore::NextEvent가 다음
// 후보를 준다.
struct StateTreeEventCandidates {
    // 대기열에서 찾을 서술이다(nullptr이면 대기열을 보지 않는다). template이 가진다.
    const StateTreeCompactEventDesc* desc = nullptr;
    // 대기열에서 다음에 볼 순번 앞과, 볼 마지막 순번이다.
    uint64 sequence = 0;
    uint64 last = 0;
    // 한 번 줄 정해진 후보다(event 없이 시도하려면 빈 포인터). 대기열을 보는 후보는 맞는 event가
    // 하나도 없었을 때만 준다.
    StateTreeSharedEvent single;
    bool hasSingle = false;

    // event 하나(또는 event 없이)로 한 번만 시도한다.
    static StateTreeEventCandidates Single(StateTreeSharedEvent event) noexcept {
        StateTreeEventCandidates candidates;
        candidates.single = Move(event);
        candidates.hasSingle = true;
        return candidates;
    }
};

} // namespace rocks
