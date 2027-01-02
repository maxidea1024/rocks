#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 세대 하나의 가지를 구불거리게 하는 법이다(Docs/Design/Foliage 17.5절 — UE
// FPVSkeletonShapingEntry). 길이는 cm다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantShapingEntry {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantShapingEntry& entry) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Shaping", Min = 1, Max = 100, SliderMax = 10,
                   Help = "Generation this entry changes. 1 is the trunk.")
    int32 generation = 1;
    ROCKS_PROPERTY(Edit, Category = "Shaping",
                   Help = "Also changes later generations that have no entry of their own.")
    bool affectsLaterGenerations = true;
    ROCKS_PROPERTY(Edit, Category = "Shaping", Min = 0, Max = 200, SliderMax = 50,
                   Units = "Centimeters", Help = "How far the noise moves branches sideways.")
    float noiseStrength = 5.0f;
    ROCKS_PROPERTY(Edit, Category = "Shaping", Min = 0.0001, Max = 1,
                   Help = "How quickly the noise changes along a branch.")
    float noiseFrequency = 0.05f;
    ROCKS_PROPERTY(Edit, Category = "Shaping", Help = "Another number gives other bends.")
    int32 noiseSeed = 0;
    ROCKS_PROPERTY(Edit, Category = "Shaping", Min = 0, Max = 1,
                   Help = "Smooths branches after the noise.")
    float smoothness = 0.0f;
};

} // namespace rocks::plant
