#pragma once

#include <Base/Types.h>

namespace rocks::detail {

// 전환 판정의 누적 수다(시험·진단).
struct HlodTransitionStats {
    // 준비를 기다리다 상한을 넘긴 셀 수다: 올라온 셀과 내려갈 셀.
    uint64 arrivalTimeouts = 0;
    uint64 holdTimeouts = 0;
    // 올라온 셀의 준비가 끝나기까지 가장 오래 걸린 시간이다(상한을 넘긴 것 제외).
    uint64 longestArrivalNanoseconds = 0;
};

} // namespace rocks::detail
