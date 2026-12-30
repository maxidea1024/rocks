#pragma once

#include <Base/Types.h>

namespace rocks {

// WorldStreamingSubsystem의 누적 수다(시험·진단). 새 맵을 시작해도 0으로 돌아가지 않는다.
struct WorldStreamingStats {
    // 셀을 새로 고른 판정과, 소스가 거의 그대로라 앞 결과를 다시 쓴 판정이다.
    uint64 selections = 0;
    uint64 reusedSelections = 0;
    // 소스를 모으거나 셀을 고르지 못해 앞 결과로 진행한 판정이다.
    uint64 failedSelections = 0;
    // 값이 유효하지 않아 뺀 소스 수다.
    uint64 rejectedSources = 0;
    uint64 startedPrepares = 0;
    // 끝나기 전에 거둔 준비와, 준비한 뒤 편입하지 않고 놓은 셀이다.
    uint64 cancelledPrepares = 0;
    uint64 droppedCells = 0;
    uint64 activatedCells = 0;
    uint64 deactivatedCells = 0;
    uint64 failedCells = 0;
    // 편입 시간 한도 때문에 편입할 셀을 다음 프레임으로 남긴 횟수다.
    uint64 adoptBudgetStops = 0;
    // 셀이 들어올 때까지 막고 기다린 횟수와, 되풀이 상한에 걸려 다 기다리지 못한 횟수다.
    uint64 blocks = 0;
    uint64 unfinishedBlocks = 0;
};

} // namespace rocks
