#pragma once

#include <Ai/DataProviders/AiDataProviderBoolValue.h>
#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/Eqs/Generators/EnvQueryGeneratorSimpleGrid.h>
#include <Meta/Annotations.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks {

// navmesh 경로로 닿는 grid 점 생성기다(UE UEnvQueryGenerator_PathingGrid — Docs/Design/AiRuntime
// 12.5절). SimpleGrid 점을 navmesh에 투영한 뒤, context에서 경로 거리 (가장 먼 점 거리 ×
// scanRangeMultiplier) 안에 닿는 다각형의 점만 남긴다. 투영은 navmesh 전용이다.
//
// 사용 예:
//   grid.gridSize.defaultValue = 1500.0f;
//   grid.scanRangeMultiplier.defaultValue = 2.0f;
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryGeneratorPathingGrid final : public EnvQueryGeneratorSimpleGrid {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryGeneratorPathingGrid(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeGenerator>>
    CreateRuntimeGenerator(EnvQueryBuildContext& context) const noexcept override;

    // 경로 방향(context → 점)이다(UE PathToItem, 기본 참 — UE도 묶기만 하고 쓰지 않는다).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Find paths from the context to points.")
    AiDataProviderBoolValue pathToItem;
    // 참이면 navigationFilter를 쓰고, 거짓이면 navmesh 기본 filter다(UE NavigationFilter None).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Use the navigation filter below.")
    bool useNavigationFilter = false;
    // 경로 거리 검색 filter다(UE NavigationFilter).
    ROCKS_PROPERTY(Edit, Category = "Generator", Help = "Navigation filter for the path search.")
    NavQueryFilter navigationFilter;
    // 가장 먼 점 거리에 곱해 검색 거리를 정한다(UE ScanRangeMultiplier, 기본 1.5).
    ROCKS_PROPERTY(Edit, Category = "Generator",
                   Help = "Multiplier on the farthest point distance for the path search.")
    AiDataProviderFloatValue scanRangeMultiplier;
};

} // namespace rocks
