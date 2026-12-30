#pragma once

#include <Ai/DataProviders/AiDataProviderBoolValue.h>
#include <Ai/Eqs/EnvQueryTest.h>
#include <Ai/Eqs/EnvQueryTraceTypes.h>
#include <Base/Guid.h>
#include <Meta/Annotations.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks {

// item과 context 사이 navmesh 경로 시험이다(UE UEnvQueryTest_Pathfinding — Docs/Design/AiRuntime
// 12.6절). PathExist는 경로가 있는지(bool), PathCost·PathLength는 값(수)이고 닿지 못하면
// EnvQueryBigNumber다. pathFromContext면 context → item 경로다.
//
// 사용 예:
//   path.testMode = EnvTestPathfinding::PathLength;
//   path.floatValueMax.defaultValue = 1500.0f;
ROCKS_CLASS()
class ROCKS_AI_API EnvQueryTestPathfinding : public EnvQueryTest {
    ROCKS_GENERATED_BODY()

public:
    explicit EnvQueryTestPathfinding(Allocator& allocator) noexcept;

    Result<UniquePtr<EnvQueryRuntimeTest>>
    CreateRuntimeTest(EnvQueryBuildContext& context) const noexcept override;

    // PathExist면 bool(Match·Constant), 아니면 수(Match면 Range) 시험이다(UE SetWorkOnFloatValues).
    void ResolveValueKind(EnvTestFilterType& runtimeFilterType,
                          EnvTestScoreEquation& runtimeScoringEquation) const noexcept override;

    // 시험 방식이다(UE TestMode, 기본 PathExist).
    ROCKS_PROPERTY(Edit, Category = "Pathfinding", Help = "What the test measures.")
    EnvTestPathfinding testMode = EnvTestPathfinding::PathExist;
    // 경로 끝 context다(UE Context, 기본 Querier).
    ROCKS_PROPERTY(Edit, Category = "Pathfinding", Help = "Context at the other end of the path.")
    Guid context;
    // 참이면 context → item, 거짓이면 item → context 경로다(UE PathFromContext, 기본 참).
    ROCKS_PROPERTY(Edit, Category = "Pathfinding", Help = "Find paths from the context to items.")
    AiDataProviderBoolValue pathFromContext;
    // 닿지 못하는 item을 버린다(UE SkipUnreachable, 기본 참 — 수 시험).
    ROCKS_PROPERTY(Edit, Category = "Pathfinding", Help = "Discard unreachable items.")
    AiDataProviderBoolValue skipUnreachable;
    // 참이면 navigationFilter를 쓰고, 거짓이면 navmesh 기본 filter다(UE FilterClass None).
    ROCKS_PROPERTY(Edit, Category = "Pathfinding", Help = "Use the navigation filter below.")
    bool useNavigationFilter = false;
    // 경로 filter다(UE FilterClass).
    ROCKS_PROPERTY(Edit, Category = "Pathfinding", Help = "Navigation filter for the paths.")
    NavQueryFilter navigationFilter;
    // navmesh를 고르는 context다(UE NavDataOverrideContext — 비면 querier agent).
    ROCKS_PROPERTY(Edit, Category = "Pathfinding",
                   Help = "Context that picks the navigation data; empty uses the querier.")
    Guid navDataOverrideContext;
};

} // namespace rocks
