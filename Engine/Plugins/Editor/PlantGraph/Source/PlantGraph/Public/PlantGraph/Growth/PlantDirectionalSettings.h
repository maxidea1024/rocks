#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 자라는 쪽의 무작위다(UE FPVDirectionalParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantDirectionalSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantDirectionalSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Directional", Min = 0, Max = 180, SliderMax = 45,
                   Units = "Degrees", Help = "Largest random turn of a tip at each step.")
    float apicalRandomAngle = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Directional", Min = 0, Max = 180, SliderMax = 45,
                   Units = "Degrees", Help = "Largest random turn of a new branch.")
    float axillaryRandomAngle = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Directional", Min = 0, Max = 180, SliderMax = 45,
                   Units = "Degrees", Help = "Largest random turn of each tip after a split.")
    float splitRandomAngle = 0.0f;
};

} // namespace rocks::plant
