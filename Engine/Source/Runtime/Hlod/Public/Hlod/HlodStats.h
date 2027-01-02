#pragma once

#include <Base/Types.h>

namespace rocks {

// World 하나의 HLOD 전환 통계다(HlodSubsystem::Stats — Docs/Design/Hlod 6.7절).
struct HlodStats {
    // 편입된 HlodActor의 상태별 수다.
    uint32 hiddenActors = 0;
    uint32 preparingActors = 0;
    uint32 shownActors = 0;
    // 이어받을 대신이 준비되기를 기다리며 남겨 둔 셀 수다.
    uint32 heldCells = 0;
    // 그릴 것이 준비되기를 기다리다 상한(hlod.transition.max_wait_ms)을 넘긴 누적 수다: 올라온 셀과
    // 내려갈 셀.
    uint64 arrivalTimeouts = 0;
    uint64 holdTimeouts = 0;
    // 올라온 셀이 준비되기까지 가장 오래 걸린 시간이다(상한을 넘긴 것 제외).
    uint64 longestArrivalNanoseconds = 0;
    // 맵의 대신 표에 없어 숨긴 HlodActor의 누적 수다. 0이 아니면 맵을 다시 쿠킹해야 한다.
    uint64 unknownActors = 0;
};

} // namespace rocks
