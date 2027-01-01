#pragma once

#include "ExtractJobKind.h"

namespace rocks::bake_extract {

// 창구에서 게임 스레드를 가장 오래 막은 일 하나다(ExtractGameLane::Stats).
struct ExtractLaneStats {
    ExtractJobKind longestKind = ExtractJobKind::Setup;
    uint64 longestNanoseconds = 0;
    // longestNanoseconds 가운데 패키지를 여는 데 든 시간이다. 이 부분은 에셋의 크기에 달려 있어
    // 나눌 수 없다.
    uint64 longestOpenNanoseconds = 0;
};

} // namespace rocks::bake_extract
