#pragma once

#include <Base/Types.h>
#include <Core/Math/Interval.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Nodes/PlantScatterShape.h>

namespace rocks::plant {

// Point Scatter 노드의 설정이다(Docs/Design/Foliage 15.4절). 씨앗을 놓을 자리를 정한다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantPointScatterSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantPointScatterSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Scatter",
                   Help = "Shape of the area the seeds are scattered in.")
    PlantScatterShape shape = PlantScatterShape::Circle;
    ROCKS_PROPERTY(Edit, Category = "Scatter", Min = 1, Max = 10000,
                   Help = "Number of seeds. A single seed is placed at the center.")
    int32 count = 1;
    ROCKS_PROPERTY(Edit, Category = "Scatter", Min = 0, Max = 1000000, Units = "Centimeters",
                   Help = "Radius of the area, or half its side.")
    float radius = 100.0f;
    ROCKS_PROPERTY(Edit, Category = "Scatter", Min = 0, Max = 1000000, Units = "Centimeters",
                   Help = "Smallest distance between two seeds.")
    float minSpacing = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Scatter",
                   Help = "Smallest and largest radius of a seed in centimeters. The stem starts "
                          "with this radius.")
    Interval<float> seedRadius{0.1f, 0.1f};
    ROCKS_PROPERTY(Edit, Category = "Scatter",
                   Help = "The same seed value always scatters the same way.")
    int32 randomSeed = 0;
};

} // namespace rocks::plant
