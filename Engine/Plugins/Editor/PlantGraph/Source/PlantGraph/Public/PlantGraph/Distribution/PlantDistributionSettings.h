#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Distribution/PlantConditionSettings.h>
#include <PlantGraph/Distribution/PlantDistributionMode.h>
#include <PlantGraph/Distribution/PlantHormoneSettings.h>
#include <PlantGraph/Distribution/PlantOrientationSettings.h>
#include <PlantGraph/Distribution/PlantParametricSettings.h>

namespace rocks::plant {

// 가지에 놓는 법 전체다(Docs/Design/Foliage 17.12절). Foliage Distributor와 Graft Distributor가
// 함께 쓴다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantDistributionSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantDistributionSettings(Allocator& allocator) noexcept
        : hormone(allocator), parametric(allocator), orientation(allocator) {
    }

    bool HasDefaultCurves() const noexcept {
        return hormone.HasDefaultCurves() && parametric.HasDefaultCurves();
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantDistributionSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantDistributionSettings& settings) noexcept;

    ROCKS_PROPERTY(
        Edit, Category = "Distribution",
        Help = "Hormone follows how the plant grew. Parametric follows the curves alone.")
    PlantDistributionMode mode = PlantDistributionMode::Hormone;
    ROCKS_PROPERTY(Edit, Category = "Distribution",
                   Help = "Another number gives other random values. Random turns have their own "
                          "seeds.")
    int32 randomSeed = 123456;
    ROCKS_PROPERTY(Edit, Category = "Hormone", EnableIf = "mode == PlantDistributionMode::Hormone",
                   Help = "Places that follow how the plant grew.")
    PlantHormoneSettings hormone;
    ROCKS_PROPERTY(Edit, Category = "Parametric",
                   EnableIf = "mode == PlantDistributionMode::Parametric",
                   Help = "Places that follow curves.")
    PlantParametricSettings parametric;
    ROCKS_PROPERTY(Edit, Category = "Orientation", FlattenStruct)
    PlantOrientationSettings orientation;
    ROCKS_PROPERTY(Edit, Category = "Conditions", FlattenStruct)
    PlantConditionSettings conditions;
};

} // namespace rocks::plant
