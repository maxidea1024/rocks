#pragma once

#include <Core/Text/Name.h>

namespace rocks {

// 몸통 옮기기 솔버가 보는 목표 하나다.
struct BodyMoverIkGoal {
    Name goal;
    // 이 목표의 몫이다(0–10). 1보다 크면 목표보다 더 간 것으로 본다.
    float influence = 1.0f;
};

} // namespace rocks
