#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Body/PlantRadiusRampSettings.h>

namespace rocks::plant {

// 줄기 메시를 만들기 전에 굵기를 고치는 설정이다(Docs/Design/Foliage 17.4절 — UE
// FPVBranchRadiusParams). 적힌 차례대로 건다.
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantBranchRadiusSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantBranchRadiusSettings(Allocator& allocator) noexcept
        : generationRamps(allocator), generationScales(allocator) {
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantBranchRadiusSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantBranchRadiusSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Branch Radius", DisplayName = "Da Vinci Strength", Min = 0,
                   Max = 1,
                   Help = "Blends toward a radius at which the wood above a fork is as thick as "
                          "below it. Needs plants grown by a Grower.")
    float daVinciStrength = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Branch Radius",
                   Help = "Curve of each generation, starting with the trunk. The last one is "
                          "used for all later generations.")
    Array<PlantRadiusRampSettings> generationRamps;
    ROCKS_PROPERTY(Edit, Category = "Branch Radius", Min = 0, Max = 1,
                   Help = "Thickens thin branches to at least this part of the thickest radius.")
    float minRadius = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Branch Radius", Min = 0, Max = 100, SliderMax = 4,
                   Help = "Scale of each generation, starting with the trunk. The last one is "
                          "used for all later generations.")
    Array<float> generationScales;
};

} // namespace rocks::plant
