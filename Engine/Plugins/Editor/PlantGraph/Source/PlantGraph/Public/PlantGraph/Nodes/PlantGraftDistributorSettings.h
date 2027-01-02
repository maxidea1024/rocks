#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <PlantGraph/Distribution/PlantDistributionSettings.h>

namespace rocks::plant {

// Graft Distributor 노드의 설정이다(Docs/Design/Foliage 17.17절 — UE UPVGraftDistributorSettings).
ROCKS_STRUCT()
struct ROCKS_PLANTGRAPH_API PlantGraftDistributorSettings {
    ROCKS_GENERATED_BODY()

    explicit PlantGraftDistributorSettings(Allocator& allocator) noexcept
        : distribution(allocator) {
        distribution.mode = PlantDistributionMode::Parametric;
    }

    bool HasDefaultCurves() const noexcept {
        return distribution.HasDefaultCurves();
    }

    // other의 값을 모두 복사한다. 오류: 할당 실패.
    Result<void> TryCopyFrom(const PlantGraftDistributorSettings& other) noexcept;

    // 리플렉션 검증 hook이다. 오류: 비유한 값이나 범위를 벗어난 값 InvalidArgument.
    static Result<void> Validate(const PlantGraftDistributorSettings& settings) noexcept;

    ROCKS_PROPERTY(Edit, Category = "Distribution", FlattenStruct)
    PlantDistributionSettings distribution;
    ROCKS_PROPERTY(Edit, Category = "Graft", Min = 0, Max = 1,
                   Help = "1 makes a graft as thick as the branch where it starts. 0 keeps its own "
                          "proportions. A graft that continues the tip of a branch always matches.")
    float radiusMatch = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Graft",
                   Help = "Estimates the light of the whole plant from its shape after grafting. "
                          "Otherwise every graft keeps the light it grew in.")
    bool isLightEstimated = true;
};

} // namespace rocks::plant
