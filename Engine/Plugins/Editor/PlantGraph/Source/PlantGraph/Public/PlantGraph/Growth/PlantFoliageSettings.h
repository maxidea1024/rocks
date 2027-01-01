#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 자라는 동안 빛을 가리고 가지를 누르는 잎이다(UE FPVFoliageParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantFoliageSettings {
    ROCKS_GENERATED_BODY()

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantFoliageSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Foliage", Min = 0, Max = 100, SliderMax = 5,
                   Help = "Size of the leaves at the tips.")
    float startScale = 0.2f;
    ROCKS_PROPERTY(Edit, Category = "Foliage", Min = 0, Max = 100, SliderMax = 5,
                   Help = "Size of the oldest leaves.")
    float endScale = 0.8f;
    ROCKS_PROPERTY(
        Edit, Category = "Foliage", Min = 0, Max = 1,
        Help = "Age of the plant at which leaves reach their full size, as a share of 100 years.")
    float developmentTime = 0.1f;
    ROCKS_PROPERTY(Edit, Category = "Foliage", Min = 0, Max = 10, SliderMax = 5,
                   Help = "Number of leaves or whorls between two buds. 0 grows no leaves.")
    int32 density = 3;
    ROCKS_PROPERTY(Edit, Category = "Foliage", Min = 0, Max = 1,
                   Help = "How fast leaves age each year.")
    float ethyleneBuildup = 0.15f;
    ROCKS_PROPERTY(Edit, Category = "Foliage", Min = 0, Max = 1, Help = "Age at which leaves fall.")
    float ethyleneThreshold = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Foliage", Min = 0, Max = 1,
                   Help = "Share of the leaves that is missing.")
    float abscisicAcid = 0.0f;
    ROCKS_PROPERTY(
        Edit, Category = "Foliage", Min = 0, Max = 1,
        Help = "Leaves stay on longer where tip auxin is strong. With an auxin falloff this "
               "is near the tips, without one it is everywhere.")
    float auxinRetention = 0.0f;
};

} // namespace rocks::plant
