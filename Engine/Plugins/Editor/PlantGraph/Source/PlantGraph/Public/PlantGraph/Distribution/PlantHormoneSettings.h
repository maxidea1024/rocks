#pragma once

#include <Base/Types.h>
#include <Core/Math/Interval.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Distribution/PlantArrangementSettings.h>

namespace rocks::plant {

// 자랄 때 남은 호르몬으로 놓는 설정이다(Docs/Design/Foliage 17.13절 — UE
// FPVDistributionHormoneBasedParams). 길이는 cm다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantHormoneSettings {
    ROCKS_GENERATED_BODY()

    // 잎차례는 어긋나기다. 메모리가 모자라면 곡선의 키가 빠진다.
    explicit PlantHormoneSettings(Allocator& allocator) noexcept;

    bool HasDefaultCurves() const noexcept {
        return spacingCurve.KeyCount() > 1 && axilAngleCurve.KeyCount() > 1 &&
               scaleCurve.KeyCount() > 1;
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantHormoneSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantHormoneSettings& settings) noexcept;

    ROCKS_PROPERTY(
        Edit, Category = "Spacing", Min = 0, Max = 1,
        Help = "Age up to which the plant has places. Higher values go further down from the tips.")
    float ethyleneThreshold = 0.85f;
    ROCKS_PROPERTY(Edit, Category = "Spacing", Min = 0.1, Max = 10000, SliderMax = 100,
                   Units = "Centimeters", Help = "Distance between two places on a branch.")
    float spacing = 30.0f;
    ROCKS_PROPERTY(Edit, Category = "Spacing",
                   Help = "Widens the spacing, from the base (0) to the tip (1) of a branch.")
    TangentCurve spacingCurve;
    ROCKS_PROPERTY(Edit, Category = "Spacing", Min = 0, Max = 1,
                   Help = "How strongly the curve widens the spacing.")
    float spacingCurveEffect = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Spacing", Min = -1, Max = 1000, SliderMax = 100,
                   Help = "Most places on one branch, counted from its tip. -1 has no limit.")
    int32 maxPerBranch = -1;
    ROCKS_PROPERTY(Edit, Category = "Arrangement",
                   Help = "How instances are placed around a branch.")
    PlantArrangementSettings arrangement;
    ROCKS_PROPERTY(
        Edit, Category = "Angle",
        Help = "Sets the angle below. Otherwise instances stand straight out from the branch.")
    bool isAxilAngleSet = true;
    ROCKS_PROPERTY(Edit, Category = "Angle", Min = -90, Max = 90, Units = "Degrees",
                   EnableIf = "isAxilAngleSet",
                   Help = "0 lies along the branch and 90 stands straight out from it.")
    float axilAngle = 35.0f;
    ROCKS_PROPERTY(Edit, Category = "Angle", EnableIf = "isAxilAngleSet",
                   Help = "Angle from the tip (0) to the base (1) of a branch, as a share of the "
                          "largest angle below.")
    TangentCurve axilAngleCurve;
    ROCKS_PROPERTY(Edit, Category = "Angle", Min = 0, Max = 90, Units = "Degrees",
                   EnableIf = "isAxilAngleSet", Help = "Angle where the curve is 1.")
    float axilAngleCurveMax = 45.0f;
    ROCKS_PROPERTY(Edit, Category = "Angle", Min = 0, Max = 1, EnableIf = "isAxilAngleSet",
                   Help = "Blends from the angle to the curve.")
    float axilAngleCurveEffect = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Scale", Min = 0, Max = 100, SliderMax = 5,
                   Help = "Size of every instance.")
    float scale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Scale", Min = 0, Max = 100, SliderMax = 5,
                   Help = "Sizes where the curve is 0 and 1.")
    Interval<float> scaleLimits = Interval<float>(0.5f, 1.0f);
    ROCKS_PROPERTY(Edit, Category = "Scale", Min = 0, Max = 100, SliderMax = 5,
                   Help = "Each instance is scaled by a random value of this range.")
    Interval<float> scaleRandom = Interval<float>(1.0f, 1.0f);
    ROCKS_PROPERTY(Edit, Category = "Scale",
                   Help = "Size from the tip (0) to the base (1) of a branch.")
    TangentCurve scaleCurve;
    ROCKS_PROPERTY(Edit, Category = "Scale", Min = 0, Max = 1,
                   Help = "Makes instances smaller on thinner branches.")
    float branchScaleImpact = 0.0f;
};

} // namespace rocks::plant
