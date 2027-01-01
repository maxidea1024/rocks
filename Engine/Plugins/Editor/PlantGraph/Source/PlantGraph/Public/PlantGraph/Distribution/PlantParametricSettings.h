#pragma once

#include <Base/Types.h>
#include <Core/Math/Interval.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Distribution/PlantArrangementSettings.h>
#include <PlantGraph/Distribution/PlantDistributionBasis.h>

namespace rocks::plant {

// 곡선과 비율로 놓는 설정이다(Docs/Design/Foliage 17.13절 — UE FPVDistributionParametricParams).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantParametricSettings {
    ROCKS_GENERATED_BODY()

    // 메모리가 모자라면 곡선의 키가 빠진다.
    explicit PlantParametricSettings(Allocator& allocator) noexcept;

    bool HasDefaultCurves() const noexcept {
        return spacingCurve.KeyCount() > 1 && axilAngleCurve.KeyCount() > 1 &&
               scaleCurve.KeyCount() > 1;
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantParametricSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantParametricSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Spacing", Min = 0, Max = 10000, SliderMax = 100,
                   Help = "Number of places on the longest branch when Spacing Basis is Branch. "
                          "With Plant, one number that follows the average length is spread "
                          "from the base of the plant to every tip.")
    int32 density = 45;
    ROCKS_PROPERTY(Edit, Category = "Spacing",
                   Help = "Plant places more on branches that start near the base. Branch places "
                          "them evenly on every branch.")
    PlantDistributionBasis spacingBasis = PlantDistributionBasis::Plant;
    ROCKS_PROPERTY(
        Edit, Category = "Spacing",
        Help =
            "Moves the places along the plant or the branch. Steep parts of the curve have fewer.")
    TangentCurve spacingCurve;
    ROCKS_PROPERTY(
        Edit, Category = "Spacing", Min = 0, Max = 1,
        Help = "Part of the plant or the branch, from base (0) to tip (1), that has places.")
    Interval<float> range = Interval<float>(0.0f, 1.0f);
    ROCKS_PROPERTY(Edit, Category = "Spacing", Min = 1, Max = 100, SliderMax = 10,
                   Help = "First generation with places. 1 is the trunk.")
    int32 firstGeneration = 1;
    ROCKS_PROPERTY(Edit, Category = "Spacing", Min = 1, Max = 100, SliderMax = 10,
                   Help = "Last generation with places.")
    int32 lastGeneration = 100;
    ROCKS_PROPERTY(Edit, Category = "Arrangement",
                   Help = "How instances are placed around a branch.")
    PlantArrangementSettings arrangement;
    ROCKS_PROPERTY(Edit, Category = "Angle", Min = -90, Max = 90, Units = "Degrees",
                   Help = "0 stands straight out from the branch and 90 lies along it.")
    float axilAngle = 35.0f;
    ROCKS_PROPERTY(Edit, Category = "Angle", Min = -45, Max = 45, Units = "Degrees",
                   Help = "Each instance is turned by a random angle of this range.")
    Interval<float> axilAngleRandom;
    ROCKS_PROPERTY(Edit, Category = "Angle", Help = "What the curve below goes along.")
    PlantDistributionBasis axilAngleBasis = PlantDistributionBasis::Plant;
    ROCKS_PROPERTY(Edit, Category = "Angle",
                   Help = "Multiplies the angle, from the start (0) to the end (1) of the range.")
    TangentCurve axilAngleCurve;
    ROCKS_PROPERTY(Edit, Category = "Scale", Min = 0, Max = 10, Help = "Size of every instance.")
    float scale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Scale", Min = 0, Max = 2,
                   Help = "Each instance is scaled by a random value of this range.")
    Interval<float> scaleRandom = Interval<float>(1.0f, 1.0f);
    ROCKS_PROPERTY(Edit, Category = "Scale", Help = "What the curve below goes along.")
    PlantDistributionBasis scaleBasis = PlantDistributionBasis::Plant;
    ROCKS_PROPERTY(Edit, Category = "Scale",
                   Help = "Multiplies the size, from the start (0) to the end (1) of the range.")
    TangentCurve scaleCurve;
    ROCKS_PROPERTY(Edit, Category = "Scale", Min = 0, Max = 1,
                   EnableIf = "scaleBasis == PlantDistributionBasis::Branch",
                   Help = "Makes instances smaller on shorter branches.")
    float branchScaleImpact = 0.0f;
};

} // namespace rocks::plant
