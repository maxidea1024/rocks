#pragma once

#include <Base/Types.h>

namespace rocks {

// 사슬을 되풀이해 푸는 정도다.
struct ChainIkOptions {
    // 끝이 목표에 이만큼 가까우면 그만 푼다(cm). 약속하는 정밀도가 아니다.
    double precision = 1.0;
    // 1보다 작으면 1이다.
    int32 maxIterations = 10;
};

} // namespace rocks
