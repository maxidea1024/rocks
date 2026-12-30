#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 렌즈 통 끝에 붙는 matte box의 가림판 하나다(UE FMatteBoxFlag — Docs/Design/Renderer 51.5.10절).
// 초점이 나간 밝은 점의 모양을 그쪽에서 잘라 낸다. 길이가 0이면 판이 없다.
ROCKS_STRUCT()
struct PostProcessMatteBoxFlag {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Matte Box Flag", Min = -90, Max = 90, Units = "Degrees",
                   Help = "Angle of the panel with the lens barrel.")
    float pitch = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Matte Box Flag", Min = 0, Max = 360, Units = "Degrees",
                   Help = "Rotation of the panel around the lens barrel.")
    float roll = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Matte Box Flag", Min = 0, SliderMax = 100,
                   Units = "Centimeters", Help = "Length of the panel. Zero removes it.")
    float length = 0.0f;

    friend bool operator==(const PostProcessMatteBoxFlag&,
                           const PostProcessMatteBoxFlag&) noexcept = default;
};

} // namespace rocks
