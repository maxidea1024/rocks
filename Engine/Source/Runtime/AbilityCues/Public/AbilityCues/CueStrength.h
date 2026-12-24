#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 신호의 정규화한 크기에 따라 달라지는 세기다(Docs/Design/Abilities 8.4절). 크기 0이면 minimum,
// 1이면 maximum이고 그 사이는 곧게 잇는다. 둘이 같으면 고정된 값이다.
//
// 예(약하게 맞으면 작게, 세게 맞으면 크게): minimum = 0.3, maximum = 1
ROCKS_STRUCT()
struct ROCKS_ABILITYCUES_API CueStrength {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Strength") float minimum = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Strength") float maximum = 1.0f;

    // magnitude(0–1)일 때의 세기다. minimum과 maximum 사이를 벗어나지 않는다. 예:
    // CuePlayContext::Magnitude().
    float At(float magnitude) const noexcept;
};

} // namespace rocks
