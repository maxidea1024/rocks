#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 리타깃 pose에서 발목을 바닥에 내린 자리에서 발바닥의 네 끝까지의 거리다(cm).
// Docs/Design/PoseRetarget 4.2절 — UE FFloorConstraintFootDefinition.
ROCKS_STRUCT()
struct FloorFootSettings {
    ROCKS_GENERATED_BODY()

    // 몸의 가운데 쪽이다.
    ROCKS_PROPERTY(Edit, Category = "Foot", Min = 0, Units = "Centimeters") float medial = 10.0f;
    // 몸의 바깥쪽이다.
    ROCKS_PROPERTY(Edit, Category = "Foot", Min = 0, Units = "Centimeters") float lateral = 10.0f;
    ROCKS_PROPERTY(Edit, Category = "Foot", Min = 0, Units = "Centimeters") float heel = 10.0f;
    // 발가락을 따로 굽히면 발가락의 뿌리까지만 적는다. 더 길면 발이 먼저 올라가 발가락이 굽지
    // 않는다.
    ROCKS_PROPERTY(Edit, Category = "Foot", Min = 0, Units = "Centimeters") float toe = 10.0f;
    // 발바닥의 높이다. 메시의 발이 바닥에 뜨거나 묻히면 고친다.
    ROCKS_PROPERTY(Edit, Category = "Foot", Units = "Centimeters") float vertical = 0.0f;
};

} // namespace rocks
