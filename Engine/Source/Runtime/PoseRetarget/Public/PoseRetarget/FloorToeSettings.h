#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 바닥에 닿으면 위로 굽힐 발가락 하나다(Docs/Design/PoseRetarget 4.2절 — UE
// FFloorConstraintToeDefinition).
ROCKS_STRUCT()
struct FloorToeSettings {
    ROCKS_GENERATED_BODY()

    // 발의 대상 사슬이다. 사슬의 세기와 필터를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Toe") Name chain;
    // 발가락의 첫 마디 본이다.
    ROCKS_PROPERTY(Edit, Category = "Toe") Name bone;
    // 본에서 발가락 끝까지의 길이다(cm).
    ROCKS_PROPERTY(Edit, Category = "Toe", Min = 0, Units = "Centimeters") float length = 4.0f;
    // 메시의 앞에서 발가락이 향하는 쪽으로 돌린 각이다(도).
    ROCKS_PROPERTY(Edit, Category = "Toe", Min = -179, Max = 179, Units = "Degrees")
    float yawOffset = 0.0f;
    // 리타깃 pose에서 발가락 끝의 높이다(cm). 메시의 발가락 바닥에 맞춘다.
    ROCKS_PROPERTY(Edit, Category = "Toe", Units = "Centimeters") float vertical = 0.0f;
};

} // namespace rocks
