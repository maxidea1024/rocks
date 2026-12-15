#pragma once

#include <Ai/DataProviders/AiDataProviderFloatValue.h>
#include <Ai/Eqs/EnvQueryTestPathfinding.h>
#include <Meta/Annotations.h>

namespace rocks {

// 경로 시험의 한 번 검색 판이다(UE UEnvQueryTest_PathfindingBatch — Docs/Design/AiRuntime 12.6절).
// context마다 경로 거리 검색을 한 번 하고(거리 = 가장 먼 item 거리 × scanRangeMultiplier), 투영한
// item 다각형이 검색 결과에 있는지·그 거리로 값을 낸다.
//
// 사용 예:
//   batch.testMode = EnvTestPathfinding::PathLength;
//   batch.scanRangeMultiplier.defaultValue = 2.0f;
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryTestPathfindingBatch final : public EnvQueryTestPathfinding {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryTestPathfindingBatch(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeTest>>
    CreateRuntimeTest(EnvQueryBuildContext& context) const noexcept override;

    // 가장 먼 item 거리에 곱해 검색 거리를 정한다(UE ScanRangeMultiplier, 기본 1.5).
    ROCKS_PROPERTY(Edit, Category = "Pathfinding",
                   Help = "Multiplier on the farthest item distance for the path search.")
    AiDataProviderFloatValue scanRangeMultiplier;
};

} // namespace rocks
