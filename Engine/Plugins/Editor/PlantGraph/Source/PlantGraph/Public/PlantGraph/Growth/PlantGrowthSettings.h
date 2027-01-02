#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Curves/TangentCurve.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Growth/PlantRampBasis.h>

namespace rocks::plant {

// 해마다 자라는 길이와 굵기, 자랄 눈을 고르는 법이다(Docs/Design/Foliage 16.7절 — UE
// FPVTrunkGrowthParams). 길이는 cm다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantGrowthSettings {
    ROCKS_GENERATED_BODY()

    // 끝눈의 곡선은 (0, 1)에서 (1, 0), 곁눈의 곡선은 (0, 0)에서 (1, 1)까지의 직선이다. 메모리가
    // 모자라면 키가 빠진다.
    explicit PlantGrowthSettings(Allocator& allocator) noexcept;

    // 만든 바로 뒤에, 기본 곡선을 모두 만들었는지다. 거짓이면 메모리가 모자랐다.
    bool HasDefaultCurves() const noexcept {
        return apicalGradient.KeyCount() > 1 && apicalBranchGradient.KeyCount() > 1 &&
               axillaryGradient.KeyCount() > 1 && axillaryBranchGradient.KeyCount() > 1;
    }

    // other의 값을 모두 복사한다. 곡선은 이 값의 allocator로 새로 만든다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantGrowthSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantGrowthSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Growth", Min = 1, Max = 100, SliderMax = 25,
                   Help = "Number of times branches can branch. 1 grows only the trunk.")
    int32 maxGeneration = 25;
    ROCKS_PROPERTY(Edit, Category = "Growth", Min = 0.001, Max = 100, SliderMax = 1,
                   Units = "Centimeters", Help = "How much the radius grows each year.")
    float yearlyRadius = 0.33f;
    ROCKS_PROPERTY(Edit, Category = "Growth", Min = 0.1, Max = 1000000, SliderMax = 1500,
                   Units = "Centimeters", Help = "Length from the base at which the curves end.")
    float plantLength = 500.0f;
    ROCKS_PROPERTY(
        Edit, Category = "Growth", Min = 0, Max = 1000000, SliderMax = 1500, Units = "Centimeters",
        Help = "Length from the trunk at which the curves of branches end. 0 never ends.")
    float branchLength = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Growth", Min = 0, Max = 100000, SliderMax = 100,
                   Units = "Centimeters", Help = "Length a tip grows each year.")
    float segmentLength = 25.0f;
    ROCKS_PROPERTY(Edit, Category = "Growth", Min = 0.001, Max = 100, SliderMax = 2,
                   Help = "Scales the length for branches.")
    float branchScale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Growth", Min = -1, Max = 1,
                   Help = "Above 0 shade makes segments longer, below 0 shorter.")
    float lengthLightImpact = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Growth", Min = 0, Max = 1,
                   Help = "Random change of each length.")
    float lengthRandomness = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Growth", Min = 0, Max = 1,
                   Help = "Turns the light, the randomness and the branch scale back. 1 makes "
                          "every segment the same.")
    float lengthBias = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Growth", Min = 0, Max = 1,
                   Help = "How much thinner seeds grow shorter and thinner plants.")
    float seedRadiusEffect = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Growth", Min = 0, Max = 1,
                   Help = "How much the branches of one whorl or split share the radius.")
    float whorlRadiusImpact = 0.5f;
    ROCKS_PROPERTY(Edit, Category = "Growth", Min = 0, Max = 1,
                   Help = "Measures the curves by height instead of length, so low branches grow "
                          "on and the crown gets flat.")
    float corymb = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Tips", Min = 0, Max = 100, SliderMax = 2,
                   Help = "Scales the chance that the tip of the trunk grows.")
    float apicalTrunkGrowth = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Tips", Min = 0, Max = 100, SliderMax = 2,
                   Help = "Scales the chance that the tip of a branch grows.")
    float apicalBranchGrowth = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Tips", Help = "Chance that a tip grows, along the plant.")
    TangentCurve apicalGradient;
    ROCKS_PROPERTY(Edit, Category = "Tips", EnableIf = "!useApicalBranchGradient",
                   Help = "Length the curve follows on branches.")
    PlantRampBasis apicalBasis = PlantRampBasis::Plant;
    ROCKS_PROPERTY(Edit, Category = "Tips", Help = "Branches use their own curve.")
    bool useApicalBranchGradient = false;
    ROCKS_PROPERTY(Edit, Category = "Tips", EnableIf = "useApicalBranchGradient",
                   Help = "Chance that the tip of a branch grows.")
    TangentCurve apicalBranchGradient;
    ROCKS_PROPERTY(Edit, Category = "Tips", EnableIf = "useApicalBranchGradient",
                   Help = "Length the curve of branches follows.")
    PlantRampBasis apicalBranchBasis = PlantRampBasis::Plant;
    ROCKS_PROPERTY(Edit, Category = "Side Buds",
                   Help = "Side buds that did not grow try again each year.")
    bool isAxillaryRetried = true;
    ROCKS_PROPERTY(Edit, Category = "Side Buds", Min = 0, Max = 100, SliderMax = 2,
                   Help = "Scales the chance that side buds of the trunk grow.")
    float axillaryTrunkGrowth = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Side Buds", Min = 0, Max = 100, SliderMax = 2,
                   Help = "Scales the chance that side buds of branches grow.")
    float axillaryBranchGrowth = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Side Buds",
                   Help = "Chance that a side bud grows, along the plant.")
    TangentCurve axillaryGradient;
    ROCKS_PROPERTY(Edit, Category = "Side Buds", EnableIf = "!useAxillaryBranchGradient",
                   Help = "Length the curve follows on branches.")
    PlantRampBasis axillaryBasis = PlantRampBasis::Plant;
    ROCKS_PROPERTY(Edit, Category = "Side Buds", Help = "Branches use their own curve.")
    bool useAxillaryBranchGradient = false;
    ROCKS_PROPERTY(Edit, Category = "Side Buds", EnableIf = "useAxillaryBranchGradient",
                   Help = "Chance that a side bud of a branch grows.")
    TangentCurve axillaryBranchGradient;
    ROCKS_PROPERTY(Edit, Category = "Side Buds", EnableIf = "useAxillaryBranchGradient",
                   Help = "Length the curve of branches follows.")
    PlantRampBasis axillaryBranchBasis = PlantRampBasis::Plant;
};

} // namespace rocks::plant
