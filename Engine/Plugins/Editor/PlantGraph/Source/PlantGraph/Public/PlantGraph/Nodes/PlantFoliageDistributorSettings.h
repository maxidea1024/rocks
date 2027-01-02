#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Distribution/PlantDistributionSettings.h>

namespace rocks::plant {

// Foliage Distributor 노드의 설정이다(Docs/Design/Foliage 17.12절 — UE
// UPVFoliageDistributorSettings). 길이는 cm다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantFoliageDistributorSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantFoliageDistributorSettings(Allocator& allocator) noexcept
        : distribution(allocator) {
    }

    bool HasDefaultCurves() const noexcept {
        return distribution.HasDefaultCurves();
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantFoliageDistributorSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantFoliageDistributorSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Distribution", FlattenStruct)
    PlantDistributionSettings distribution;
    ROCKS_PROPERTY(
        Edit, Category = "Foliage", Min = 0, Max = 10000, SliderMax = 100, Units = "Centimeters",
        Help = "Leaves out places closer than this to the foliage of earlier distributors.")
    float maskDistance = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Foliage", Min = 0, Max = 10, SliderMax = 1,
                   Help = "Moves foliage out from the middle of the branch. 1 is the bark.")
    float trunkOffset = 0.0f;
};

} // namespace rocks::plant
