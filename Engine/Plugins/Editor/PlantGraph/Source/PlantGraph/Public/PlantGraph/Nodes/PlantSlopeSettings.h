#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Nodes/PlantSlopePivot.h>

namespace rocks::plant {

// Slope 노드의 설정이다(Docs/Design/Foliage 15.4절 — UE FPVSlopeParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantSlopeSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantSlopeSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Slope", Min = -90, Max = 90, Units = "Degrees",
                   Help = "Angle of the ground the plant grows on.")
    float slopeAngle = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Slope", Min = -180, Max = 180, Units = "Degrees",
                   Help = "Heading the ground slopes toward.")
    float slopeDirection = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Slope", Min = 0, Max = 100, SliderMax = 10,
                   Help = "How quickly the plant turns back upright. 0 keeps all of it tilted.")
    float bendStrength = 2.0f;
    ROCKS_PROPERTY(Edit, Category = "Slope",
                   Help = "Tilt the ground around the origin, or each plant around its own base.")
    PlantSlopePivot pivot = PlantSlopePivot::Origin;
};

} // namespace rocks::plant
