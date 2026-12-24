#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 시간 눈금 하나다(BuildTimeTicks).
struct TimeTick {
    double time = 0;
    // 큰 눈금이면 참이다. 큰 눈금에만 글자를 단다.
    bool major = false;
    // 큰 눈금 둘의 한가운데인 작은 눈금이다. 조금 길게 그린다.
    bool half = false;
};

} // namespace rocks::ui
