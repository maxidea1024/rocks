#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 몸통 옮기기 솔버가 보는 목표 하나다.
ROCKS_STRUCT()
struct BodyMoverIkGoal {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Body Mover") Name goal;
    // 이 목표의 몫이다(0–10). 1보다 크면 목표보다 더 간 것으로 본다.
    ROCKS_PROPERTY(Edit, Category = "Body Mover", Min = 0, Max = 10) float influence = 1.0f;
};

} // namespace rocks
